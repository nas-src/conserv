module;

#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>

module conserv;

import std;
import :error;
import :event_loop;
import :event_loop_impl;
import :scope_exit;
import :task;
import :timer_heap;
import :with_stop_token;


namespace conserv::detail {
namespace {


constexpr std::size_t wait_event_limit  = 64;
constexpr std::int64_t max_wait_ms      = 3'600'000; // 1 час
constexpr std::size_t ready_batch_limit = 64;


/// Помечаем указатель `wakeup_slot*` младшим битом `1`, чтобы отличать его от `fd_record*`.
void* encode_wakeup_fd(int efd) noexcept {
  return reinterpret_cast<void*>((static_cast<std::uintptr_t>(static_cast<std::uint32_t>(efd)) << 1) | 1u);
}


bool is_wakeup_ptr(void* ptr) noexcept {
  return (reinterpret_cast<std::uintptr_t>(ptr) & 1u) != 0;
}


int decode_wakeup_fd(void* ptr) noexcept {
  return static_cast<int>(reinterpret_cast<std::uintptr_t>(ptr) >> 1);
}


} // namespace


wait_result io_waiter::consume_result() noexcept {
  const wait_result result = [this] {
    switch (phase.exchange(phase::idle)) {
    case phase::cancelled:
    case phase::delivered_cancelled:
      return wait_result::cancelled;
    default:
      return wait_result::completed;
    }
  }();
  decided.store(false);
  return result;
}


poller::poller() {
  ep_fd_ = ::epoll_create1(EPOLL_CLOEXEC);
  if (ep_fd_ < 0) {
    throw system_error(errno, "epoll_create1");
  }
}


poller::~poller() {
  if (ep_fd_ >= 0) {
    ::close(ep_fd_);
  }
}


int poller::native_handle() const noexcept {
  return ep_fd_;
}


void poller::register_slot(wakeup_slot& slot) {
  const int efd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (efd < 0) {
    throw system_error(errno, "eventfd: creating worker wake descriptor");
  }

  struct ::epoll_event ev{};
  ev.events = EPOLLIN | EPOLLET;
  ev.data.ptr = encode_wakeup_fd(efd);

  if (::epoll_ctl(ep_fd_, EPOLL_CTL_ADD, efd, &ev) < 0) {
    const int err = errno;
    ::close(efd);
    throw system_error(err, "epoll_ctl: registering worker wake eventfd");
  }

  slot.efd = efd;
  std::lock_guard lock(slots_mutex_);
  slots_.push_back(slot);
}


void poller::unregister_slot(wakeup_slot& slot) noexcept {
  {
    std::lock_guard lock(slots_mutex_);
    slots_.erase(slots_.iterator_to(slot));
  }

  if (slot.efd >= 0) {
    (void)::epoll_ctl(ep_fd_, EPOLL_CTL_DEL, slot.efd, nullptr);
    ::close(slot.efd);
    slot.efd = -1;
  }
}


void poller::notify_one() noexcept {
  std::lock_guard lock(slots_mutex_);

  wakeup_slot* target = nullptr;
  for (wakeup_slot& slot : slots_) {
    if (slot.sleeping.load()) {
      target = &slot;
      break;
    }
  }

  if (target == nullptr && !slots_.empty()) {
    target = &slots_.front();
  }

  if (target != nullptr) {
    trigger_slot(*target);
  }
}


void poller::notify_all() noexcept {
  std::lock_guard lock(slots_mutex_);
  for (wakeup_slot& slot : slots_) {
    trigger_slot(slot);
  }
}


void poller::trigger_slot(const wakeup_slot& slot) noexcept {
  if (slot.efd < 0) {
    return;
  }
  const std::uint64_t one = 1;
  while (true) {
    const ssize_t rc = ::write(slot.efd, &one, sizeof(one));
    if (rc >= 0 || errno != EINTR) {
      break;
    }
  }
}


bool poller::sync_fd_record(fd_record& rec, bool add_if_missing) noexcept {
  std::uint32_t mask = 0;
  if (rec.read_waiter != nullptr) {
    mask |= EPOLLIN;
  }
  if (rec.write_waiter != nullptr) {
    mask |= EPOLLOUT;
  }

  if (mask == 0) {
    if (rec.in_epoll) {
      (void)::epoll_ctl(ep_fd_, EPOLL_CTL_DEL, rec.fd, nullptr);
      rec.in_epoll = false;
    }
    return true;
  }

  struct ::epoll_event ev{};
  ev.events = mask | EPOLLET | EPOLLONESHOT;
  ev.data.ptr = &rec;

  const int op = rec.in_epoll ? EPOLL_CTL_MOD : EPOLL_CTL_ADD;
  if (!rec.in_epoll && !add_if_missing) {
    return false;
  }

  while (true) {
    if (::epoll_ctl(ep_fd_, op, rec.fd, &ev) == 0) {
      rec.in_epoll = true;
      return true;
    }
    if (errno == EINTR) {
      continue;
    }
    // Если fd был закрыт снаружи и переоткрыт ядром — пробуем EPOLL_CTL_ADD
    if (op == EPOLL_CTL_MOD && errno == ENOENT) {
      rec.in_epoll = false;
      return sync_fd_record(rec, true);
    }
    return false;
  }
}


void poller::arm(int fd, std::int16_t filter, io_waiter& waiter) {
  std::lock_guard lock(io_mutex_);

  if (!waiter.coroutine) {
    throw logic_error("io_waiter::coroutine_ must be assigned before arm_fd()");
  }

  if (waiter.phase.load() != io_waiter::phase::idle) {
    throw logic_error("io_waiter is re-armed before consuming the previous result");
  }

  const bool is_read = (static_cast<std::uint16_t>(filter) & EPOLLIN) != 0;
  const bool is_write = (static_cast<std::uint16_t>(filter) & EPOLLOUT) != 0;
  if (!is_read && !is_write) {
    throw logic_error("invalid epoll filter passed to poller::arm");
  }

  auto& rec_ptr = fds_[fd];
  if (!rec_ptr) {
    rec_ptr = std::make_unique<fd_record>();
    rec_ptr->fd = fd;
  }

  io_waiter*& slot = is_read ? rec_ptr->read_waiter : rec_ptr->write_waiter;
  if (slot != nullptr) {
    throw logic_error("descriptor event is already being awaited by another coroutine");
  }

  slot = &waiter;
  waiter.phase.store(io_waiter::phase::armed);

  if (!sync_fd_record(*rec_ptr, true)) {
    const int err = errno;
    slot = nullptr;
    waiter.phase.store(io_waiter::phase::idle);
    if (rec_ptr->read_waiter == nullptr && rec_ptr->write_waiter == nullptr && !rec_ptr->in_epoll) {
      fds_.erase(fd);
    }
    throw system_error(err, "epoll_ctl: arming descriptor event");
  }
}


bool poller::cancel(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  std::lock_guard lock(io_mutex_);

  const auto it = fds_.find(fd);
  if (it != fds_.end()) {
    fd_record& rec = *it->second;
    const bool is_read = (static_cast<std::uint16_t>(filter) & EPOLLIN) != 0;
    io_waiter*& slot = is_read ? rec.read_waiter : rec.write_waiter;

    if (slot == &waiter) {
      if (waiter.phase.load() != io_waiter::phase::armed) {
        return false;
      }
      waiter.phase.store(io_waiter::phase::cancelled);
      slot = nullptr;
      (void)sync_fd_record(rec, false);
      if (rec.read_waiter == nullptr && rec.write_waiter == nullptr && !rec.in_epoll) {
        fds_.erase(it);
      }
      return waiter.decided.exchange(true);
    }
  }

  if (waiter.phase.load() == io_waiter::phase::delivered) {
    waiter.phase.store(io_waiter::phase::delivered_cancelled);
  }
  return false;
}


void poller::release(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  std::lock_guard lock(io_mutex_);

  const auto it = fds_.find(fd);
  if (it == fds_.end()) {
    return;
  }

  fd_record& rec = *it->second;
  const bool is_read = (static_cast<std::uint16_t>(filter) & EPOLLIN) != 0;
  io_waiter*& slot = is_read ? rec.read_waiter : rec.write_waiter;

  if (slot != &waiter || waiter.phase.load() != io_waiter::phase::armed) {
    return;
  }

  waiter.phase.store(io_waiter::phase::dead);
  slot = nullptr;
  (void)sync_fd_record(rec, false);
  if (rec.read_waiter == nullptr && rec.write_waiter == nullptr && !rec.in_epoll) {
    fds_.erase(it);
  }
}


void poller::take_waiters(
  void* event_ptr,
  std::uint32_t revents,
  std::vector<std::coroutine_handle<>>& batch
) noexcept {
  if (event_ptr == nullptr) {
    return;
  }

  // 1. Пробуждение рабочего потока через eventfd
  if (is_wakeup_ptr(event_ptr)) {
    const int efd = decode_wakeup_fd(event_ptr);
    std::lock_guard lock(slots_mutex_);
    for (const wakeup_slot& slot : slots_) {
      if (slot.efd == efd) {
        std::uint64_t val = 0;
        while (::read(efd, &val, sizeof(val)) > 0) {
          // Вычитываем счётчик eventfd полностью (EPOLLET)
        }
        break;
      }
    }
    return;
  }

  // 2. Событие на файловом дескрипторе (EPOLLIN / EPOLLOUT / ошибки)
  std::lock_guard lock(io_mutex_);

  auto* rec = static_cast<fd_record*>(event_ptr);
  const auto it = fds_.find(rec->fd);
  if (it == fds_.end() || it->second.get() != rec) {
    return;
  }

  const bool err_or_hup = (revents & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) != 0;
  const bool fire_read = ((revents & EPOLLIN) != 0) || err_or_hup;
  const bool fire_write = ((revents & EPOLLOUT) != 0) || err_or_hup;

  auto extract_slot = [&](io_waiter*& slot) {
    if (slot == nullptr) {
      return;
    }
    io_waiter* w = std::exchange(slot, nullptr);
    if (w->phase.load() != io_waiter::phase::armed) {
      return;
    }
    w->phase.store(io_waiter::phase::delivered);
    if (w->decided.exchange(true) && w->coroutine) {
      batch.push_back(w->coroutine);
    }
  };

  if (fire_read) {
    extract_slot(rec->read_waiter);
  }
  if (fire_write) {
    extract_slot(rec->write_waiter);
  }

  // Поскольку был установлен EPOLLONESHOT, дескриптор автоматически дизармирован ядром.
  // Если второй ожидающий слот остался активным — перевзводим его в epoll; иначе удаляем запись.
  if (rec->read_waiter != nullptr || rec->write_waiter != nullptr) {
    (void)sync_fd_record(*rec, true);
  } else {
    (void)::epoll_ctl(ep_fd_, EPOLL_CTL_DEL, rec->fd, nullptr);
    rec->in_epoll = false;
    fds_.erase(it);
  }
}


int poller::wait(struct ::epoll_event* events, int max_events, int timeout_ms) {
  const int count = ::epoll_wait(ep_fd_, events, max_events, timeout_ms);
  if (count >= 0) {
    return count;
  }

  if (errno == EINTR) {
    return 0;
  }

  throw system_error(errno, "epoll_wait: waiting for kernel events");
}


event_loop_impl& event_loop_impl::current() {
  if (!current_) {
    throw logic_error("event_loop_impl::current() called outside of event_loop_impl::run()");
  }
  return *current_;
}


event_loop_impl::~event_loop_impl() {
  std::deque<std::coroutine_handle<>> leftover;
  {
    std::lock_guard lock(ready_mutex_);
    leftover.swap(ready_);
  }
  for (auto& coro : leftover) {
    if (coro) {
      coro.destroy();
    }
  }
}


void event_loop_impl::run() {
  if (stopping_.load()) {
    return;
  }

  event_loop_impl* previous = current_;
  current_ = this;
  auto restore_current = scope_exit{[previous]() noexcept {
    current_ = previous;
  }};

  detail::poller::wakeup_slot slot{};
  poller_.register_slot(slot);
  auto leave_loop = scope_exit{[this, &slot]() noexcept {
    poller_.unregister_slot(slot);
    if (!stopping_.load() && !ready_empty()) {
      poller_.notify_one();
    }
  }};

  std::vector<std::coroutine_handle<>> batch;
  batch.reserve(64);
  std::array<struct ::epoll_event, wait_event_limit> events{};

  for (;;) {
    expire_timers(batch);
    drain_ready(batch);
    resume_batch(batch);

    if (stopping_.load()) {
      poller_.notify_all();
      break;
    }

    sleepers_.fetch_add(1);
    if (stopping_.load() || !ready_empty() || has_due_timer()) {
      sleepers_.fetch_sub(1);
      continue;
    }

    const int timeout_ms = next_timeout_ms();

    int count = 0;
    slot.sleeping.store(true);
    try {
      count = poller_.wait(events.data(), static_cast<int>(events.size()), timeout_ms);
    } catch (...) {
      slot.sleeping.store(false);
      sleepers_.fetch_sub(1);
      raise_fatal();
      throw;
    }
    slot.sleeping.store(false);
    sleepers_.fetch_sub(1);

    collect_events(count, events.data(), batch);
  }

  if (std::exception_ptr fatal = fatal_error()) {
    std::rethrow_exception(fatal);
  }
}


void event_loop_impl::stop() noexcept {
  stopping_.store(true);
  poller_.notify_all();
}


void event_loop_impl::spawn(task tsk) {
  schedule(tsk.release());
}


void event_loop_impl::schedule(std::coroutine_handle<> coroutine) {
  if (!coroutine) {
    return;
  }

  {
    std::lock_guard lock(ready_mutex_);
    ready_.push_back(coroutine);
  }

  if (current_ == this) {
    return;
  }

  if (sleepers_.load() != 0) {
    poller_.notify_one();
  }
}


bool event_loop_impl::ready_empty() noexcept {
  std::lock_guard lock(ready_mutex_);
  return ready_.empty();
}


bool event_loop_impl::has_due_timer() noexcept {
  std::lock_guard lock(timers_mutex_);
  return !timers_.empty() && timers_.next_deadline() <= std::chrono::steady_clock::now();
}


void event_loop_impl::drain_ready(std::vector<std::coroutine_handle<>>& batch) {
  bool has_more = false;
  {
    std::lock_guard lock(ready_mutex_);
    const std::size_t count = std::min(ready_.size(), ready_batch_limit);
    for (std::size_t i = 0; i < count; ++i) {
      batch.push_back(ready_.front());
      ready_.pop_front();
    }
    has_more = !ready_.empty();
  }

  if (has_more && sleepers_.load() != 0) {
    poller_.notify_one();
  }
}


void event_loop_impl::expire_timers(std::vector<std::coroutine_handle<>>& batch) {
  const auto now = std::chrono::steady_clock::now();
  bool has_more = false;
  std::array<timer_node*, ready_batch_limit> callbacks{};
  std::size_t callback_count = 0;

  {
    std::lock_guard lock(timers_mutex_);
    while (batch.size() < ready_batch_limit && callback_count < ready_batch_limit) {
      timer_node* node = timers_.pop_expired(now);
      if (node == nullptr) {
        break;
      }
      if (node->phase.load() == timer_node::phase::armed) {
        node->phase.store(timer_node::phase::fired);
      }
      if (node->decided.exchange(true)) {
        if (node->on_fire) {
          callbacks[callback_count++] = node;
        } else {
          batch.push_back(node->coroutine);
        }
      }
    }
    has_more = !timers_.empty() && timers_.next_deadline() <= now;
  }

  for (std::size_t i = 0; i < callback_count; ++i) {
    callbacks[i]->on_fire(*callbacks[i]);
  }

  if (has_more && sleepers_.load() != 0) {
    poller_.notify_one();
  }
}


void event_loop_impl::resume_batch(std::vector<std::coroutine_handle<>>& batch) {
  if (batch.empty()) {
    return;
  }

  std::size_t index = 0;

  try {
    for (; index < batch.size(); ++index) {
      batch[index].resume();
    }
  } catch (...) {
    try {
      std::lock_guard lock(ready_mutex_);
      for (std::size_t rest = index + 1; rest < batch.size(); ++rest) {
        ready_.push_back(batch[rest]);
      }
    } catch (...) {
    }
    throw;
  }

  batch.clear();
}


int event_loop_impl::next_timeout_ms() noexcept {
  std::chrono::steady_clock::time_point deadline{};
  {
    std::lock_guard lock(timers_mutex_);
    if (timers_.empty()) {
      return -1; // Бесконечное ожидание до пробуждения
    }
    deadline = timers_.next_deadline();
  }

  const auto remaining = deadline - std::chrono::steady_clock::now();
  if (remaining <= std::chrono::steady_clock::duration::zero()) {
    return 0;
  }

  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(remaining).count();
  return static_cast<int>(std::min<std::int64_t>(ms + 1, max_wait_ms));
}


void event_loop_impl::collect_events(
  int count,
  const struct ::epoll_event* events,
  std::vector<std::coroutine_handle<>>& batch
) {
  for (int i = 0; i < count; ++i) {
    poller_.take_waiters(events[i].data.ptr, events[i].events, batch);
  }
}


void event_loop_impl::enqueue(std::coroutine_handle<> coroutine) noexcept {
  {
    std::lock_guard lock(ready_mutex_);
    ready_.push_back(coroutine);
  }
  if (sleepers_.load() != 0) {
    poller_.notify_one();
  }
}


void event_loop_impl::raise_fatal() noexcept {
  {
    std::lock_guard lock(fatal_mutex_);
    if (!fatal_) {
      fatal_ = std::current_exception();
    }
  }
  stopping_.store(true, std::memory_order_seq_cst);
  poller_.notify_all();
}


std::exception_ptr event_loop_impl::fatal_error() noexcept {
  std::lock_guard lock(fatal_mutex_);
  return fatal_;
}


bool event_loop_impl::arm_timer(timer_node& node, const std::stop_token& token) {
  bool wake = false;
  {
    std::lock_guard lock(timers_mutex_);

    const auto phase = node.phase.load();
    const bool fresh = phase == timer_node::phase::idle;
    if (!fresh && phase != timer_node::phase::armed) {
      throw logic_error("timer_node is re-armed before consuming the previous result");
    }

    try {
      timers_.erase(node);
      timers_.push(node);
    } catch (...) {
      if (fresh) {
        node.phase.store(timer_node::phase::idle);
      }
      throw;
    }

    if (fresh) {
      node.phase.store(timer_node::phase::armed);
    }
    wake = timers_.is_front(node);
  }

  if (token.stop_possible()) {
    node.cancel_hook.emplace(token, [this, &node] {
      cancel_timer(node);
    });
  }

  if (wake && sleepers_.load() != 0) {
    poller_.notify_one();
  }

  return !node.decided.exchange(true);
}


void event_loop_impl::cancel_timer(timer_node& node) noexcept {
  bool requeue = false;
  {
    std::lock_guard lock(timers_mutex_);
    switch (node.phase.load()) {
      case timer_node::phase::armed:
        node.phase.store(timer_node::phase::cancelled);
        timers_.erase(node);
        requeue = true;
        break;
      case timer_node::phase::fired:
        node.phase.store(timer_node::phase::fired_cancelled);
        break;
      default:
        break;
    }
  }

  if (requeue && node.decided.exchange(true)) {
    enqueue(node.coroutine);
  }
}


void event_loop_impl::release_timer(timer_node& node) noexcept {
  std::lock_guard lock(timers_mutex_);
  if (node.phase.load() == timer_node::phase::armed) {
    node.phase.store(timer_node::phase::dead);
    timers_.erase(node);
  }
}


bool event_loop_impl::arm_fd(
  int fd,
  std::int16_t filter,
  io_waiter& waiter,
  const std::stop_token& token
) {
  poller_.arm(fd, filter, waiter);

  if (token.stop_possible()) {
    waiter.cancel_hook.emplace(token, [this, &waiter, fd, filter] {
      cancel_fd(fd, filter, waiter);
    });
  }

  return !waiter.decided.exchange(true);
}


void event_loop_impl::cancel_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  if (poller_.cancel(fd, filter, waiter)) {
    enqueue(waiter.coroutine);
  }
}


void event_loop_impl::release_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  poller_.release(fd, filter, waiter);
}


} // namespace conserv::detail

