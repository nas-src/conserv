export module conserv:timer_heap;

import std;


namespace conserv::detail {


/// @brief Результат завершения ожидания после возобновления корутины.
export
enum class wait_result {
  completed,  ///< Ожидание завершилось штатно (событие доставлено / срок наступил).
  cancelled,  ///< Ожидание отменено через `cancel_timer`/`detail::cancel_fd`.
};


/// @brief Интрузивный узел кучи таймеров `timer_heap`.
///
/// Помимо позиционных полей кучи, узел несёт фазовую машину заявок,
/// исключающую двойное возобновление корутины и Use-After-Free при
/// многопоточном `run()`:
///  - в каждый момент времени ровно один участник — воркер, забравший истёкший
///    таймер в батч, либо отменитель через `cancel_timer` — владеет правом
///    возобновления; проигравшая гонку сторона ничего не возобновляет, а лишь
///    помечает желание отмены;
///  - арбитр `decided_` устраняет гонку регистрации: завершение, случившееся
///    в окне между `arm_timer()` и фактической приостановкой корутины
///    (внутри `await_suspend`), не возобновляется циклом — awaiter узнаёт об
///    этом из возвращённого `arm_timer()` значения и возобновляет корутину
///    сам (inline), что исключает одновременный доступ к фрейму;
///  - возобновлённая корутина забирает итог ровно одним вызовом
///    `consume_result()` в `await_resume()`.
///
/// @note Тип является некопируемым и неперемещаемым: интрузивные узлы
///       обязаны сохранять адрес.
///
/// @note Узел в один момент времени может принадлежать только одной куче.
export
struct timer_node {
  using clock         = std::chrono::steady_clock;
  using time_point    = clock::time_point;
  using stop_callback = std::stop_callback<std::function<void()>>;
  using fire_callback = std::function<void(timer_node&)>;

  /// @brief Фаза заявки на возобновление корутины (служебное поле).
  /// @internal
  ///
  /// Переходы выполняются только циклом событий под блокировкой его
  /// мьютекса таймеров, поэтому записи никогда не гонят друг друга;
  /// атомарность нужна лишь для чтения в `consume_result()` на потоке
  /// возобновлённой корутины.
  ///
  /// `idle` — узел свободен, допускается регистрация (`arm_timer`);
  /// `armed` — узел в куче, ждёт наступления срока или отмены;
  /// `fired` — срок наступил, заявка захвачена для возобновления;
  /// `fired_cancelled` — срок наступил, но отмена успела попросить отмену
  ///                     раньше возобновления — итог для `await_resume`
  ///                     приводится к `cancelled` (семантика Boost.Asio:
  ///                     отмена перехватывает даже поставленный в очередь
  ///                     обработчик);
  /// `cancelled` — отменитель забрал возобновление себе, корутина
  ///               переочередена (`cancel_timer`);
  /// `dead` — узел снят без возобновления (`release_timer`); фаза терминальная.
  enum class phase : std::uint8_t {
    idle,
    armed,
    fired,
    fired_cancelled,
    cancelled,
    dead,
  };

  std::chrono::steady_clock::time_point deadline;            ///< Абсолютный момент срабатывания (заполняется до регистрации).
  std::coroutine_handle<>               coroutine;           ///< Корутина, возобновляемая при срабатывании.
  fire_callback                         on_fire;             ///< Если задан — вызывается вместо возобновления coroutine.
  std::atomic<phase>                    phase = phase::idle; ///< Фаза заявки; меняется только циклом событий.
  std::atomic<bool>                     decided = false;     ///< Арбитр однократного решения «кто возобновляет».
  std::size_t                           index = 0;           ///< Позиция узла в массиве кучи (корректна только при linked).
  bool                                  linked = false;      ///< Находится ли узел в куче.
  std::optional<stop_callback>          cancel_hook{};       ///< Крючок кооперативной отмены

  timer_node() = default;

  timer_node(const timer_node&) = delete;
  timer_node& operator=(const timer_node&) = delete;

  /// @brief Забирает итог ожидания; вызывается ровно один раз из `await_resume()`.
  ///
  /// Переводит узел обратно в `idle` (допускает повторную регистрацию, арбитр
  /// `decided` сбрасывается) и возвращает результат: `fired` — `completed`;
  /// `cancelled` и `fired_cancelled` — `cancelled`; остальные фазы трактуются
  /// как `completed` (узел не был зарегистрирован либо уже потреблён).
  ///
  /// @note Повторный вызов после потребления безопасен, но результатом всегда будет `completed`.
  wait_result consume_result() noexcept;
};


/// @brief Интрузивная двоичная куча таймеров, отсортированная по возрастанию
///        дедлайна (`timer_node::deadline_`).
///
/// Кроссплатформенный контейнер без системных зависимостей: узлы встраиваются
/// во внешние объекты, куча хранит только указатели и индексы. Все операции
/// изменения структуры — O(log n): вставка (`push`), удаление произвольного
/// узла (`erase`) и извлечение головного (`pop_expired`).
///
/// @note Класс не потокобезопасен: синхронизацию параллельного доступа
///       обеспечивает владелец (например, `event_loop` через мьютекс).
///
/// @note Узел обязан быть снят (`erase`/`pop_expired`/`clear`) до своего
///       разрушения и до разрушения кучи.
class timer_heap {
public:
  timer_heap() = default;

  timer_heap(const timer_heap&) = delete;
  timer_heap& operator=(const timer_heap&) = delete;

  /// @brief Вставляет узел, читая срок и корутину из его полей `deadline_`/`coroutine_`.
  /// @param node Узел, не принадлежащий в данный момент ни одной куче.
  /// @return `true`, если узел вставлен; `false`, если он уже в куче (без изменений).
  /// @throws std::bad_alloc При нехватке памяти под рост массива
  ///         (состояние кучи и узла при выбросе не меняется).
  bool push(timer_node& node);

  /// @brief Снимает узел независимо от его позиции в куче.
  /// @return `true`, если узел находился в куче; `false` — безопасный no-op.
  bool erase(timer_node& node) noexcept;

  /// @brief Извлекает самый ранний узел среди тех, чей срок не позднее `now`.
  /// @param now Граница «уже истёкших» сроков (обычно `clock::now()`).
  /// @return Узел с наступившим сроком либо `nullptr`; узел снимается с кучи.
  timer_node* pop_expired(timer_node::time_point now) noexcept;

  /// @brief Проверяет, является ли узел головой кучи (самым ранним таймером).
  bool is_front(const timer_node& node) const noexcept;

  /// @brief Возвращает срок самого раннего таймера.
  /// @pre Куча не пуста (`!empty()`).
  timer_node::time_point next_deadline() const noexcept;

  /// @brief Проверяет, что куча пуста.
  bool empty() const noexcept;

  /// @brief Возвращает количество зарегистрированных узлов.
  std::size_t size() const noexcept;

  /// @brief Снимает все узлы, не разрушая их.
  void clear() noexcept;

private:
  /// @brief Убирает узел на позиции `index`, перестраивая кучу.
  void detach_at(std::size_t index) noexcept;

  /// @brief Поднимает узел на позиции `index`, пока он раньше родителя.
  void sift_up(std::size_t index) noexcept;

  /// @brief Опускает узел на позиции `index`, пока он позже наименьшего ребёнка.
  void sift_down(std::size_t index) noexcept;

private:
  std::vector<timer_node*> heap_;  ///< Массив кучи; heap_[i]->index_ == i.
};


} // namespace conserv::detail
