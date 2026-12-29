module;

#include <sys/epoll.h>
#include <sys/eventfd.h>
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
export
struct io_waiter {
  enum class phase : std::uint8_t {
    idle,
    armed,
    delivered,
    delivered_cancelled,
    cancelled,
    dead,
  };

  using stop_callback = std::stop_callback<std::function<void()>>;

  std::coroutine_handle<>      coroutine;          ///< Корутина, возобновляемая при готовности.
  std::atomic<phase>           phase{phase::idle}; ///< Фаза заявки.
  std::atomic<bool>            decided{false};     ///< Арбитр однократного решения «кто возобновляет».
  std::optional<stop_callback> cancel_hook;        ///< Крючок кооперативной отмены.

  io_waiter() = default;

  io_waiter(const io_waiter&) = delete;
  io_waiter& operator=(const io_waiter&) = delete;

  /// @brief Забирает итог ожидания; вызывается ровно один раз из `await_resume()`.
  wait_result consume_result() noexcept;
};


/// @brief Обёртка над Linux `epoll` + `eventfd`. @internal
class poller {
public:
  /// @brief Узел реестра пробуждений; живёт на стеке `event_loop::run()`.
  struct wakeup_slot : intrusive_list_hook<> {
    int               efd = -1;          ///< Неблокирующий eventfd данного рабочего потока.
    std::atomic<bool> sleeping{false};   ///< Подсказка: владелец слота заблокирован в epoll_wait().
  };

public:
  poller();
  ~poller();

  poller(const poller&) = delete;
  poller& operator=(const poller&) = delete;

  int native_handle() const noexcept;

  /// @brief Создаёт `eventfd` и регистрирует слот пробуждения потока в `epoll`.
  void register_slot(wakeup_slot& slot);

  /// @brief Удаляет слот из `epoll` и закрывает его `eventfd`.
  void unregister_slot(wakeup_slot& slot) noexcept;

  /// @brief Пробуждает один рабочий поток (предпочтителен спящий).
  void notify_one() noexcept;

  /// @brief Пробуждает все рабочие потоки (используется при остановке цикла).
  void notify_all() noexcept;

  /// @brief Регистрирует одноразовое ожидание события дескриптора (`EPOLLIN` или `EPOLLOUT`).
  void arm(int fd, std::int16_t filter, io_waiter& waiter);

  /// @brief Захватывает отмену ожидания дескриптора (кооперативная отмена).
  bool cancel(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

  /// @brief Снимает ожидание без возобновления (RAII деструктора awaiter'а).
  void release(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

  /// @brief Извлекает ожидание, соответствующее доставленному событию ядра (`EPOLLIN` / `EPOLLOUT` / ошибки).
  void take_waiters(
    void* event_ptr,
    std::uint32_t revents,
    std::vector<std::coroutine_handle<>>& batch
  ) noexcept;

  /// @brief Ожидает события ядра с таймаутом в миллисекундах (`-1` — бесконечно).
  int wait(struct ::epoll_event* events, int max_events, int timeout_ms);

private:
  /// @brief Состояние зарегистрированного файлового дескриптора в `epoll`.
  struct fd_record {
    int         fd = -1;
    io_waiter*  read_waiter = nullptr;
    io_waiter*  write_waiter = nullptr;
    bool        in_epoll = false;
  };

  /// @brief Пересчитывает маску событий `fd_record` и применяет `EPOLL_CTL_ADD/MOD/DEL`.
  bool sync_fd_record(fd_record& rec, bool add_if_missing) noexcept;

  /// @brief Записывает `1` в `eventfd` указанного слота.
  static void trigger_slot(const wakeup_slot& slot) noexcept;

private:
  int                                                 ep_fd_ = -1;  ///< Дескриптор epoll.
  std::mutex                                          slots_mutex_; ///< Защита реестра слотов пробуждения.
  intrusive_list<wakeup_slot>                         slots_;       ///< Слоты рабочих потоков.
  std::mutex                                          io_mutex_;    ///< Защита реестра ожиданий дескрипторов.
  std::unordered_map<int, std::unique_ptr<fd_record>> fds_;         ///< Зарегистрированные fd -> fd_record.
};


/// @brief Платформозависимое состояние `event_loop` (Linux epoll). @internal
export
class event_loop_impl {
public:
  static event_loop_impl& current();

public:
  event_loop_impl() = default;
  ~event_loop_impl();

  event_loop_impl(const event_loop_impl&) = delete;
  event_loop_impl& operator=(const event_loop_impl&) = delete;

  void run();
  void stop() noexcept;
  void spawn(task tsk);
  void schedule(std::coroutine_handle<> coroutine);

  bool ready_empty() noexcept;
  bool has_due_timer() noexcept;

  void drain_ready(std::vector<std::coroutine_handle<>>& batch);
  void expire_timers(std::vector<std::coroutine_handle<>>& batch);
  void resume_batch(std::vector<std::coroutine_handle<>>& batch);

  /// @brief Вычисляет таймаут до головы кучи таймеров в миллисекундах (`-1` — бесконечность).
  int next_timeout_ms() noexcept;

  /// @brief Разбирает события `epoll_wait`.
  void collect_events(
    int count,
    const struct ::epoll_event* events,
    std::vector<std::coroutine_handle<>>& batch
  );

  void enqueue(std::coroutine_handle<> coroutine) noexcept;
  void raise_fatal() noexcept;
  std::exception_ptr fatal_error() noexcept;

  bool arm_timer(timer_node& node, const std::stop_token& token);
  void cancel_timer(timer_node& node) noexcept;
  void release_timer(timer_node& node) noexcept;

  bool arm_fd(int fd, std::int16_t filter, io_waiter& waiter, const std::stop_token& token);
  void cancel_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept;
  void release_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept;

private:
  static inline thread_local event_loop_impl* current_ = nullptr;

  poller                              poller_;
  std::atomic<bool>                   stopping_{false};
  std::atomic<int>                    sleepers_{0};
  std::mutex                          ready_mutex_;
  std::deque<std::coroutine_handle<>> ready_;
  std::mutex                          timers_mutex_;
  timer_heap                          timers_;
  std::mutex                          fatal_mutex_;
  std::exception_ptr                  fatal_;
};


} // namespace conserv::detail
