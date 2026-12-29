module;

#include <sys/event.h>
#include <unistd.h>
#include <cstdint>

export module conserv:event_loop_impl;

import std;
import :event_loop;
import :intrusive_list;
import :timer_heap;


namespace conserv::detail {


/// @brief Узел одноразового ожидания готовности дескриптора (фильтра мультиплексора).
/// @internal
///
/// Служебный контракт для модулей-партнёров (сетевой ввод-вывод, файлы и т.п.),
/// не предназначен для прикладного кода. Встраивается во фрейм awaitable-операции
/// и обязан находиться по стабильному адресу всё время регистрации.
///
/// Узел несёт фазовую машину заявок, исключающую двойное возобновление
/// (Use-After-Free при многопоточном `run()`):
///  - в каждый момент времени ровно один участник — воркер, забравший доставленное
///    событие в батч (`take_waiter`), либо отменитель (`cancel_fd`) — владеет
///    правом возобновления; проигравшая гонку сторона никогда не трогает корутину,
///    а лишь помечает желание отмены;
///  - арбитр `decided_` устраняет гонку регистрации: завершение, случившееся в
///    окне между `arm_fd()` и фактической приостановкой корутины (внутри
///    `await_suspend`), не возобновляется циклом — awaiter узнаёт об этом из
///    возвращённого `arm_fd()` значения и возобновляет корутину сам (inline),
///    что исключает одновременный доступ к фрейму;
///  - возобновлённая корутина забирает итог ровно одним вызовом
///    `consume_result()` из `await_resume()`.
///
/// Правила использования во awaiter'е:
///  1. до `arm_fd()` заполнить `coroutine`;
///  2. `await_suspend` возвращает результат `arm_fd()` напрямую и после этого
///     не обращается к полям фрейма (право возобновления опубликовано);
///  3. из `await_resume()` вызвать `consume_result()`; `wait_result::cancelled`
///     трактуется как `conserv::cancelled_error`;
///  4. из деструктора awaiter'а вызвать `release_fd()` (снятие без
///     возобновления) — никогда не `cancel_fd()`;
///  5. кооперативная отмена передаётся в `arm_fd()` параметром `token`:
///     цикл сам регистрирует `std::stop_callback` и переочередит корутину с
///     итогом `cancelled`. Самостоятельно ставить корутину в `schedule()` либо
///     поднимать собственный `stop_callback` запрещено: это создало бы
///     второго владельца возобновления и гонку с батчем воркера.
export
struct io_waiter {
  /// @brief Фаза заявки на возобновление корутины (служебное поле).
  /// @internal
  ///
  /// Все переходы выполняются циклом событий под блокировкой реестра
  /// дескрипторов, поэтому записи не гонят друг друга; атомарность нужна лишь
  /// для чтения в `consume_result()` на потоке возобновлённой корутины.
  ///
  /// `idle` — узел свободен, допускается регистрация (`arm_fd`);
  /// `armed` — узел зарегистрирован, ждёт события или отмены;
  /// `delivered` — событие доставлено, заявка захвачена для возобновления;
  /// `delivered_cancelled` — событие доставлено, но отмена успела попросить
  ///                          отмену раньше возобновления — итог для
  ///                          `await_resume` приводится к `cancelled`
  /// `cancelled` — отменитель забрал возобновление себе, корутина
  ///               переочередена (`cancel_fd`);
  /// `dead` — узел снят без возобновления (`release_fd`); фаза терминальная.
  enum class phase : std::uint8_t {
    idle,
    armed,
    delivered,
    delivered_cancelled,
    cancelled,
    dead,
  };

  using stop_callback = std::stop_callback<std::function<void()>>;

  std::coroutine_handle<>      coroutine{};        ///< Корутина, возобновляемая при готовности (заполняется до arm_fd()).
  std::atomic<phase>           phase{phase::idle}; ///< Фаза заявки; меняется только циклом событий.
  std::atomic<bool>            decided{false};     ///< Арбитр однократного решения «кто возобновляет».
  std::optional<stop_callback> cancel_hook{};      ///< Крючок кооперативной отмены

  io_waiter() = default;

  io_waiter(const io_waiter&) = delete;
  io_waiter& operator=(const io_waiter&) = delete;

  /// @brief Забирает итог ожидания; вызывается ровно один раз из `await_resume()`.
  ///
  /// Переводит узел обратно в `idle` (допускает повторную регистрацию, арбитр
  /// `decided_` сбрасывается) и возвращает результат: `delivered` —
  /// `completed`; `cancelled` и `delivered_cancelled` — `cancelled`; остальные
  /// фазы трактуются как `completed` (узел не был зарегистрирован либо уже
  /// потреблён).
  ///
  /// @note Повторный вызов после потребления безопасен, но результатом
  ///       всегда будет `completed`.
  wait_result consume_result() noexcept;
};


/// @brief Обёртка над `kqueue`/`kevent`. @internal
///
/// Инкапсулирует системный дескриптор мультиплексора, реестр слотов пробуждения
/// рабочих потоков (по одному knote `EVFILT_USER` на поток `run()`) и реестр
/// одноразовых ожиданий дескрипторов (`EV_ADD | EV_CLEAR | EV_ONESHOT`,
/// `udata` — указатель на узел ожидания).
///
/// Все изменения knote подаются отдельными вызовами kevent() с пустым
/// eventlist: совмещение changelist и eventlist заблокировало бы поток до
/// первого события и позволяло бы «съесть» чужое пробуждение.
class poller {
public:
  /// @brief Узел реестра пробуждений; живёт на стеке `event_loop::run()`.
  struct wakeup_slot : intrusive_list_hook<> {
    std::atomic<bool> sleeping{false}; ///< Подсказка: владелец слота, вероятно, заблокирован в kevent().
  };

public:
  /// @brief Создаёт дескриптор `kqueue`.
  /// @throws conserv::system_error При сбое `kqueue()`.
  poller();

  /// @brief Закрывает дескриптор `kqueue`; все knote ядра освобождаются автоматически.
  ~poller();

  poller(const poller&) = delete;
  poller& operator=(const poller&) = delete;

  /// @brief Возвращает дескриптор `kqueue`.
  int native_handle() const noexcept;

  /// @brief Регистрирует слот пробуждения потока (knote `EVFILT_USER`, ident — адрес слота).
  /// @throws conserv::system_error При сбое регистрации.
  void register_slot(wakeup_slot& slot);

  /// @brief Снимает слот пробуждения потока; ожидающие срабатывания удаляются вместе с knote.
  void unregister_slot(wakeup_slot& slot) noexcept;

  /// @brief Пробуждает один рабочий поток (предпочтителен спящий).
  void notify_one() noexcept;

  /// @brief Пробуждает все рабочие потоки (используется при остановке цикла).
  void notify_all() noexcept;

  /// @brief Регистрирует одноразовое ожидание события дескриптора.
  ///
  /// Переводит узел `idle -> armed` под реестром; при сбое kevent откатывает
  /// состояние и выбрасывает `conserv::system_error`.
  ///
  /// @throws conserv::logic_error Если `waiter.coroutine_` пуст, узел не был
  ///         потреблён после предыдущей регистрации либо (fd, filter) уже
  ///         ожидается другой корутиной.
  /// @throws conserv::system_error При сбое `kevent`.
  void arm(int fd, std::int16_t filter, io_waiter& waiter);

  /// @brief Захватывает отмену ожидания дескриптора (кооперативная отмена).
  ///
  /// @return `true`, если заявка на возобновление забрана отменителем И приостановка
  ///         уже опубликована (арбитр `decided_` решён в пользу цикла): узел
  ///         переведён в `cancelled`, снят с реестра и knote удалён (наилучшим
  ///         образом; ENOENT не критичен), вызывающий обязан переочередить
  ///         `waiter.coroutine_`. `false` — событие уже в полёте (узел помечен
  ///         `delivered_cancelled`, корутину трогать нельзя), приостановка ещё не
  ///         опубликована (awaiter возобновит корутину сам) либо ожидание уже
  ///         завершено/снято.
  bool cancel(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

  /// @brief Снимает ожидание без возобновления (RAII деструктора awaiter'а).
  ///
  /// Идемпотентен: для чужой либо уже снятой регистрации — no-op. При снятии
  /// узел переводится в терминальную фазу `dead`.
  void release(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

  /// @brief Извлекает ожидание, соответствующее доставленному событию ядра.
  ///
  /// Захватывает заявку `armed -> delivered`: удаляет запись реестра и возвращает
  /// дескриптор корутины, который с этого момента принадлежит исключительно
  /// батчу вызвавшего воркера. Устаревшие события (отмена, снятие, перерегистрация
  /// (fd, filter) другим узлом) отбрасываются сравнением udata и фазы.
  ///
  /// Арбитр `io_waiter::decided_`: если приостановка ещё не опубликована
  /// (awaiter внутри `await_suspend`), событие молча откладывается — корутину
  /// возобновит сам awaiter (inline), цикл её не трогает.
  std::coroutine_handle<> take_waiter(int fd, std::int16_t filter, void* udata) noexcept;

  /// @brief Ожидает события ядра с относительным таймаутом (`nullptr` — бесконечно).
  /// @return Количество событий; 0 при `EINTR` (пересчёт таймаутов выполняет `run()`).
  /// @throws conserv::system_error При фатальном сбое `kevent`.
  int wait(struct ::kevent* events, int max_events, const struct ::timespec* timeout);

private:
  /// @brief Применяет изменение knote и немедленно возвращается.
  bool try_apply(const struct ::kevent& change) noexcept;

  /// @brief Требует захваченный `slots_mutex_`: срабатывание EVFILT_USER слота.
  bool trigger_slot(std::uintptr_t ident) noexcept;

  /// @brief Ключ реестра ожиданий: (fd, filter) -> waiter.
  static std::uint64_t descriptor_key(int fd, std::int16_t filter) noexcept;

private:
  using armed_map = std::unordered_map<std::uint64_t, io_waiter*>;

  int                         kq_fd_ = -1;   ///< Дескриптор kqueue.
  std::mutex                  slots_mutex_;  ///< Защита реестра слотов пробуждения.
  intrusive_list<wakeup_slot> slots_;        ///< Слоты.
  std::mutex                  io_mutex_;     ///< Защита реестра ожиданий дескрипторов.
  armed_map                   armed_;        ///< Зарегистрированные (fd, filter) -> waiter.
};


/// @brief Платформозависимое состояние `event_loop` (kqueue). @internal
///
/// Реализует ядро цикла: очередь готовых корутин (MPSC), кучу таймеров,
/// батч-возобновления с возвратом не начатого хвоста при исключении, протокол
/// сна воркеров (счётчик `sleepers_` + целевые пробуждения), фатальные сбои
/// kevent (остановка цикла во всех потоках и переброс исключения) и служебный
/// контракт таймеров/дескрипторов. Оркестрацию выполняют методы
/// `conserv::event_loop` (см. event_loop_impl_kqueue.cpp).
export
class event_loop_impl {
public:
  /// @brief Возвращает ссылку на event_loop_impl запущенный в текущем потоке.
  /// @return Ссылка на активный экземпляр `event_loop_impl`.
  /// @throws conserv::logic_error Если метод вызван вне активного вызова `event_loop_impl::run()`.
  static event_loop_impl& current();

public:
  /// @brief Инициализирует мультиплексор; при сбое выбрасывает `conserv::system_error`.
  event_loop_impl() = default;
  ~event_loop_impl();

  event_loop_impl(const event_loop_impl&) = delete;
  event_loop_impl& operator=(const event_loop_impl&) = delete;

  /// @brief Запускает цикл обработки событий в текущем потоке до вызова `stop()`.
  void run();

  /// @brief Потокобезопасно инициирует остановку цикла событий во всех потоках, вызвавших `run()`.
  void stop() noexcept;

  /// @brief Планирует корневую фоновую задачу для выполнения в цикле событий.
  void spawn(task tsk);

  /// @brief Потокобезопасно ставит приостановленную корутину в очередь на возобновление.
  void schedule(std::coroutine_handle<> coroutine);

  /// @brief Очередь готовых корутин пуста.
  bool ready_empty() noexcept;

  /// @brief Есть таймер, чей срок уже наступил.
  bool has_due_timer() noexcept;

  /// @brief Переносит все готовые корутины из общей очереди в `batch`.
  void drain_ready(std::vector<std::coroutine_handle<>>& batch);

  /// @brief Переносит в `batch` корутины истёкших таймеров, захватывая заявки `armed -> fired`.
  ///
  /// Узлы с неопубликованной приостановкой (арбитр `decided_` не решён) откладываются:
  /// их корутины возобновят сами awaiter'ы (inline), цикл их не трогает.
  void expire_timers(std::vector<std::coroutine_handle<>>& batch);

  /// @brief Возобновляет батч; не начатый хвост при исключении возвращается в очередь.
  void resume_batch(std::vector<std::coroutine_handle<>>& batch);

  /// @brief Вычисляет относительный таймаут до головы кучи таймеров (`nullptr` — бесконечность).
  const struct ::timespec* next_timeout(struct ::timespec& storage) noexcept;

  /// @brief Разбирает события ядра: заявки ожиданий дескрипторов попадают в батч, пробуждения игнорируются.
  void collect_events(
    int count,
    const struct ::kevent* events,
    std::vector<std::coroutine_handle<>>& batch
  );

  /// @brief Ставит корутину в общую очередь и будит одного воркера (переочередка отмен,
  ///        возобновления по таймерам и т.п.).
  void enqueue(std::coroutine_handle<> coroutine) noexcept;

  /// @brief Сохраняет летящее исключение как фатальный сбой и останавливает цикл во всех потоках.
  void raise_fatal() noexcept;

  /// @brief Копия сохранённого фатального сбоя (если был).
  std::exception_ptr fatal_error() noexcept;

  /// @brief Регистрирует таймер (служебный контракт `detail::arm_timer`).
  ///
  /// Вне блокировки кучи регистрирует крючок отмены `cancel_hook_` и публикует
  /// приостановку арбитром `decided_`; возвращает вердикт suspend/inline.
  ///
  /// @throws conserv::logic_error Если узел не был потреблён после предыдущей регистрации.
  /// @throws std::bad_alloc При нехватке памяти (состояние узла не меняется).
  bool arm_timer(timer_node& node, const std::stop_token& token);

  /// @brief Кооперативная отмена таймера (служебный контракт `detail::cancel_timer`).
  void cancel_timer(timer_node& node) noexcept;

  /// @brief Снятие таймера без возобновления (служебный контракт `detail::release_timer`).
  void release_timer(timer_node& node) noexcept;

  /// @brief Регистрирует ожидание дескриптора (служебный контракт `detail::arm_fd`).
  ///
  /// Вне блокировки реестра регистрирует крючок отмены `cancel_hook_` и публикует
  /// приостановку арбитром `decided_`; возвращает вердикт suspend/inline.
  ///
  /// @throws conserv::logic_error/system_error Как у `poller::arm`.
  bool arm_fd(int fd, std::int16_t filter, io_waiter& waiter, const std::stop_token& token);

  /// @brief Кооперативная отмена ожидания дескриптора (служебный контракт `detail::cancel_fd`).
  void cancel_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

  /// @brief Снятие ожидания без возобновления (служебный контракт `detail::release_fd`).
  void release_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

private:
  static inline thread_local event_loop_impl* current_ = nullptr;

  poller                              poller_{};        ///< Системный мультиплексор (kqueue).
  std::atomic<bool>                   stopping_{false}; ///< Флаг окончательной остановки для всех потоков run().
  std::atomic<int>                    sleepers_{0};     ///< Воркеры между отметкой «ложусь спать» и возвратом из kevent().
  std::mutex                          ready_mutex_{};   ///< Защита очереди готовых корутин.
  std::deque<std::coroutine_handle<>> ready_{};         ///< Очередь готовых к возобновлению корутин.
  std::mutex                          timers_mutex_{};  ///< Защита кучи таймеров.
  timer_heap                          timers_{};        ///< Куча таймеров (deadline по возрастанию).
  std::mutex                          fatal_mutex_{};   ///< Защита слота фатальной ошибки.
  std::exception_ptr                  fatal_{};         ///< Первый фатальный сбой внутреннего ожидания.
};


} // namespace conserv::detail
