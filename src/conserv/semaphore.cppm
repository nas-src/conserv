export module conserv:semaphore;

import std;
import :awaitable;
import :error;
import :event_loop;
import :intrusive_list;


namespace conserv {


export
class semaphore;


/// @brief RAII-обёртка, автоматически освобождающая разрешение `semaphore` при разрушении.
///
/// Возвращается методом `semaphore::acquire_scoped()`. Поддерживает перемещение (`move-only`).
export
class [[nodiscard]] semaphore_guard {
public:
  /// @brief Создаёт пустой гард, не удерживающий разрешение семафора.
  semaphore_guard() noexcept = default;

  /// @brief Создаёт гард, принимающий ответственность за освобождение одного разрешения `sem`.
  /// @param sem Ссылка на семафор, у которого уже захвачено разрешение.
  explicit semaphore_guard(semaphore& sem) noexcept;

  /// @brief Конструктор перемещения. Передаёт владение разрешением от `rhs` к `*this`.
  /// @param rhs Исходный гард (после перемещения становится пустым).
  semaphore_guard(semaphore_guard&& rhs) noexcept;

  /// @brief Автоматически возвращает разрешение в семафор, если оно не было освобождено вручную.
  ~semaphore_guard();

  semaphore_guard(const semaphore_guard&) = delete;
  semaphore_guard& operator=(const semaphore_guard&) = delete;

  /// @brief Оператор перемещающего присваивания.
  /// @param rhs Исходный гард.
  /// @return Ссылка на `*this`.
  semaphore_guard& operator=(semaphore_guard&& rhs) noexcept;

  /// @brief Досрочно освобождает разрешение семафора.
  ///
  /// Безопасен при повторном вызове или вызове на пустом гарде (ничего не делает).
  void unlock() noexcept;

  /// @brief Проверяет, удерживает ли объект активное разрешение.
  /// @return `true`, если разрешение удерживается; иначе `false`.
  bool owns_lock() const noexcept { return sem_ != nullptr; }

private:
  semaphore* sem_ = nullptr;
};


/// @brief Асинхронный семафор с поддержкой очередей ожидания в порядке FIFO и кооперативной отмены.
///
/// Позволяет ограничивать количество одновременно выполняемых корутин (например,
/// число параллельных соединений к БД или HTTP-запросов) без блокировки потоков `event_loop`.
///
/// Поддерживает прерывание ожидания при срабатывании `std::stop_token` текущей корутины.
///
/// @note Тип является потокобезопасным, некопируемым и неперемещаемым (`non-copyable`, `non-movable`).
///
/// @code
/// conserv::semaphore sem(3); // Максимум 3 одновременные задачи
///
/// conserv::task worker() {
///   auto guard = co_await sem.acquire_scoped();
///   // Не более 3 корутин одновременно находятся здесь
///   co_await do_work();
/// } // Автоматический release() при выходе из области видимости
/// @endcode
export
class semaphore {
public:
  /// @brief Создаёт асинхронный семафор с заданным начальным количеством разрешений.
  /// @param initial_count Начальное число доступных разрешений (может быть `0`).
  /// @throws conserv::invalid_argument Если `initial_count < 0`.
  explicit semaphore(std::ptrdiff_t initial_count = 0);

  ~semaphore() = default;

  semaphore(const semaphore&) = delete;
  semaphore& operator=(const semaphore&) = delete;

  /// @brief Асинхронно запрашивает одно разрешение у семафора.
  ///
  /// Если доступных разрешений нет (`count == 0`), приостанавливает текущую корутину
  /// и ставит её в очередь ожидания FIFO до вызова `release()` или запроса отмены.
  ///
  /// @return Объект ожидания `awaitable<void>`.
  /// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
  /// @throws conserv::logic_error Если операция приостановилась вне контекста `event_loop::run()`.
  awaitable<void> acquire();

  /// @brief Асинхронно запрашивает одно разрешение и возвращает RAII-гард `semaphore_guard`.
  /// @return Объект `awaitable<semaphore_guard>`, автоматически вызывающий `release()` при разрушении.
  /// @throws conserv::cancelled_error При отмене ожидания через `std::stop_token`.
  /// @throws conserv::logic_error Если операция приостановилась вне контекста `event_loop::run()`.
  awaitable<semaphore_guard> acquire_scoped();

  /// @brief Пытается захватить разрешение без приостановки корутины.
  /// @return `true`, если разрешение успешно захвачено; `false`, если доступных разрешений нет.
  bool try_acquire() noexcept;

  /// @brief Возвращает `update` разрешений семафору, пробуждая ожидающие корутины в порядке FIFO.
  /// @param update Количество возвращаемых разрешений (по умолчанию `1`).
  /// @throws conserv::invalid_argument Если `update < 0`.
  void release(std::ptrdiff_t update = 1);

  /// @brief Возвращает текущее количество доступных (свободных) разрешений.
  std::ptrdiff_t available() const noexcept;

private:
  /// @brief Интрузивный узел ожидающей корутины, размещаемый во фрейме `acquire_awaiter`.
  ///
  /// Использует однократный атомарный арбитр `decided` для исключения гонки между
  /// возобновлением из `release()`, отменой через `std::stop_callback` и публикацией
  /// приостановки в `await_suspend()`.
  struct waiter_node : intrusive_list_hook<> {
    using stop_callback = std::stop_callback<std::function<void()>>;

    event_loop*                  loop = nullptr;     ///< Цикл событий для возобновления корутины.
    std::coroutine_handle<>      coroutine{};        ///< Дескриптор приостановленной корутины.
    std::atomic<bool>            decided{false};     ///< Арбитр однократного решения «кто возобновляет».
    bool                         cancelled = false;  ///< Флаг отмены (меняется только под `mutex_` до извлечения из списка).
    std::optional<stop_callback> cancel_hook{};      ///< Крючок кооперативной отмены.
  };

  /// @brief Объект ожидания (`awaiter`) для асинхронного захвата разрешения.
  struct acquire_awaiter {
    semaphore&      sem;
    std::stop_token token;
    waiter_node     node{};

    ~acquire_awaiter() noexcept;

    bool await_ready() const noexcept;
    bool await_suspend(std::coroutine_handle<> caller);
    void await_resume();
  };

  /// @brief Обрабатывает запрос кооперативной отмены для узла `node`.
  void cancel_waiter(waiter_node& node) noexcept;

private:
  mutable std::mutex          mutex_;    ///< Защита счётчика разрешений и списка ожидающих.
  std::ptrdiff_t              count_;    ///< Текущее число свободных разрешений.
  intrusive_list<waiter_node> waiters_;  ///< Очередь ожидающих корутин (FIFO).
};


} // namespace conserv
