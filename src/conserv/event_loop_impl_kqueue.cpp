module;

#include <sys/event.h>
#include <sys/time.h>
#include <sys/types.h>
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


/// @brief Размер буфера событий одного вызова kevent().
constexpr std::size_t wait_event_limit = 64;

/// @brief Верхняя граница одного разового ожидания.
/// Защищает от переполнений при гигантских таймаутах: долгие таймеры обслуживаются
/// серией пробуждений с перепроверкой кучи (корректность не страдает).
constexpr std::int64_t max_wait_seconds = 3600;

/// @brief Максимальное число готовых корутин, забираемых из `ready_` за одну итерацию.
/// Ограничивает размер батча одного воркера, чтобы не отдавать всю очередь
/// первому проснувшемуся потоку и равномерно распределять нагрузку по пулу.
constexpr std::size_t ready_batch_limit = 64;


} // namespace


wait_result io_waiter::consume_result() noexcept {
  const wait_result result = [this] {
    switch (phase.exchange(phase::idle)) {
    case phase::cancelled:
    case phase::delivered_cancelled:
      return wait_result::cancelled;
    default:
      // delivered — событие доставлено; idle/dead — не был зарегистрирован
      // либо уже потреблён: трактуем как completed (мягкая защита от
      // повторного вызова).
      return wait_result::completed;
    }
  }();
  decided.store(false); // Сброс арбитра для повторной регистрации.
  return result;
}


poller::poller() {
  kq_fd_ = ::kqueue();
  if (kq_fd_ < 0) {
    throw system_error(errno, "kqueue");
  }
}


poller::~poller() {
  if (kq_fd_ >= 0) {
    ::close(kq_fd_);
  }
}


int poller::native_handle() const noexcept {
  return kq_fd_;
}


void poller::register_slot(wakeup_slot& slot) {
  struct ::kevent change{};
  EV_SET(
    &change,
    reinterpret_cast<std::uintptr_t>(&slot),
    EVFILT_USER,
    EV_ADD | EV_CLEAR,
    0,
    0,
    nullptr
  );

  if (!try_apply(change)) {
    throw system_error(errno, "kevent: registering worker wake event");
  }

  std::lock_guard lock(slots_mutex_);
  slots_.push_back(slot);
}


void poller::unregister_slot(wakeup_slot& slot) noexcept {
  {
    std::lock_guard lock(slots_mutex_);
    slots_.erase(slots_.iterator_to(slot));
  }

  // Срабатывания, не успевшие дойти до kevent(), удаляются вместе с knote.
  struct ::kevent change{};
  EV_SET(
    &change,
    reinterpret_cast<std::uintptr_t>(&slot),
    EVFILT_USER,
    EV_DELETE,
    0,
    0,
    nullptr
  );

  try_apply(change); // ENOENT и прочие сбои не критичны: поток покидает цикл.
}


void poller::notify_one() noexcept {
  std::lock_guard lock(slots_mutex_);

  // Предпочитаем слот, чей владелец действительно (вероятно) спит:
  // подсказка изменяется только самим потоком-владельцем и лишь влияет на цель.
  wakeup_slot* target = nullptr;
  for (wakeup_slot& slot : slots_) {
    if (slot.sleeping.load()) {
      target = &slot;
      break;
    }
  }

  if (target == nullptr) {
    if (!slots_.empty()) {
      target = &slots_.front();
    }
  }

  if (target != nullptr) {
    // Пробуждение «в пустоту» (владелец в работе) безвредно: knote останется
    // сработавшим, и ближайший kevent() владельца вернётся мгновенно.
    trigger_slot(reinterpret_cast<std::uintptr_t>(target));
  }
}


void poller::notify_all() noexcept {
  std::lock_guard lock(slots_mutex_);
  for (wakeup_slot& slot : slots_) {
    trigger_slot(reinterpret_cast<std::uintptr_t>(&slot));
  }
}


void poller::arm(int fd, std::int16_t filter, io_waiter& waiter) {
  struct ::kevent change{};
  EV_SET(
    &change,
    static_cast<std::uintptr_t>(fd),
    filter,
    EV_ADD | EV_CLEAR | EV_ONESHOT,
    0,
    0,
    &waiter
  );

  // Реестр, фаза узла и knote согласуются под одним мьютексом: событие
  // физически не может прийти раньше реестра, повторная регистрация
  // (fd, filter) обнаруживается, а при сбое kevent состояние откатывается.
  std::lock_guard lock(io_mutex_);

  if (!waiter.coroutine) {
    throw logic_error("io_waiter::coroutine_ must be assigned before arm_fd()");
  }

  if (waiter.phase.load() != io_waiter::phase::idle) {
    throw logic_error("io_waiter is re-armed before consuming the previous result");
  }

  auto [entry, inserted] = armed_.try_emplace(descriptor_key(fd, filter), &waiter);
  if (!inserted) {
    throw logic_error("descriptor event is already being awaited by another coroutine");
  }

  waiter.phase.store(io_waiter::phase::armed);
  if (!try_apply(change)) {
    waiter.phase.store(io_waiter::phase::idle); // Откат: ожидание не зарегистрировано.
    armed_.erase(entry);
    throw system_error(errno, "kevent: arming descriptor event");
  }
}


bool poller::cancel(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  std::lock_guard lock(io_mutex_);
  const auto entry = armed_.find(descriptor_key(fd, filter));
  if (entry != armed_.end() && entry->second == &waiter) {
    if (waiter.phase.load() != io_waiter::phase::armed) {
      return false; // Неуязвимо по инварианту реестра; защита от будущих правок.
    }
    // Наша заявка ещё не разобрана ядром: забираем возобновление себе.
    // С этого момента доставленное (даже уже вычисленное) событие будет
    // отброшено в take_waiter по фазе cancelled — корутину трогает только
    // вызывающий (переочередка через event_loop_impl::enqueue).
    waiter.phase.store(io_waiter::phase::cancelled);
    armed_.erase(entry);

    struct ::kevent change{};
    EV_SET(
      &change,
      static_cast<std::uintptr_t>(fd),
      filter,
      EV_DELETE,
      0,
      0,
      nullptr
    );

    try_apply(change); // KNote мог уже сработать (EV_ONESHOT) — ENOENT не критичен.

    // Арбитр однократного решения: опубликована ли приостановка? Если нет —
    // отмена случилась в окне регистрации (внутри await_suspend), корутину
    // трогать нельзя: awaiter возобновит её сам (inline), итог cancelled
    // уже записан в фазе.
    return waiter.decided.exchange(true);
  }

  // Записи нет: ожидание либо уже разобрано ядром (заявка в батче воркера),
  // либо снято/завершено ранее. В первом случае лишь помечаем желание отмены —
  // корутину переочередять нельзя: ею монопольно владеет батч воркера, и
  // возобновление с delivered_cancelled приведёт await_resume к cancelled.
  if (waiter.phase.load() == io_waiter::phase::delivered) {
    waiter.phase.store(io_waiter::phase::delivered_cancelled);
  }
  return false;
}


void poller::release(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  std::lock_guard lock(io_mutex_);
  const auto entry = armed_.find(descriptor_key(fd, filter));

  if (entry == armed_.end() || entry->second != &waiter) {
    return; // Снятие чужой или уже снятой регистрации запрещено контрактом.
  }

  if (waiter.phase.load() != io_waiter::phase::armed) {
    return; // Неуязвимо по инварианту реестра; защита от будущих правок.
  }

  // Терминальная фаза: корутина не возобновляется, узел не подлежит
  // повторной регистрации. Позднее событие (в полёте ядра) будет отброшено
  // в take_waiter по фазе dead.
  waiter.phase.store(io_waiter::phase::dead);
  armed_.erase(entry);

  struct ::kevent change{};
  EV_SET(
    &change,
    static_cast<std::uintptr_t>(fd),
    filter,
    EV_DELETE,
    0,
    0,
    nullptr
  );

  try_apply(change); // KNote мог уже сработать (EV_ONESHOT) — ENOENT не критичен.
}


std::coroutine_handle<> poller::take_waiter(int fd, std::int16_t filter, void* udata) noexcept {
  std::lock_guard lock(io_mutex_);
  const auto entry = armed_.find(descriptor_key(fd, filter));
  if (entry == armed_.end() || static_cast<void*>(entry->second) != udata) {
    // Устаревшее событие: ожидание отменено/снято, либо (fd, filter) уже
    // перерегистрирован другим узлом (kqueue обновляет udata при повторном
    // EV_ADD) — событие не принадлежит зарегистрированному ожиданию.
    return {};
  }

  io_waiter& waiter = *entry->second;
  if (waiter.phase.load() != io_waiter::phase::armed) {
    // Заявку уже забрал отменитель (cancelled) либо узел снят (dead):
    // возобновление принадлежит другой стороне, событие молча отбрасываем.
    return {};
  }

  // Захватываем возобновление себе: с этого момента и до конца resume()
  // (либо до возврата хвоста в общую очередь при исключении) корутина
  // монопольно принадлежит батчу этого воркера.
  waiter.phase.store(io_waiter::phase::delivered);
  armed_.erase(entry);

  // Арбитр однократного решения: если приостановка ещё не опубликована
  // (awaiter ещё внутри await_suspend), событие откладывается — корутину
  // возобновит сам awaiter (inline), цикл её не трогает.
  if (!waiter.decided.exchange(true)) {
    return {};
  }

  return waiter.coroutine;
}


int poller::wait(struct ::kevent* events, int max_events, const struct ::timespec* timeout) {
  const int count = ::kevent(kq_fd_, nullptr, 0, events, max_events, timeout);
  if (count >= 0) {
    return count;
  }

  if (errno == EINTR) {
    // Возврат без событий: run() пересчитает и таймеры, и оставшееся время
    // (относительный таймаут нельзя переиспользовать — иначе возможен пересып).
    return 0;
  }

  throw system_error(errno, "kevent: waiting for kernel events");
}


bool poller::try_apply(const struct ::kevent& change) noexcept {
  while (true) {
    if (::kevent(kq_fd_, &change, 1, nullptr, 0, nullptr) >= 0) {
      return true;
    }

    if (errno == EINTR) {
      // С nevents == 0 ожидания нет, на практике недостижимо. Повтор безвреден:
      // EV_ADD идемпотентен, а лишний EV_DELETE вернёт ENOENT — он игнорируется.
      continue;
    }
    return false;
  }
}


bool poller::trigger_slot(std::uintptr_t ident) noexcept {
  struct ::kevent change{};
  EV_SET(
    &change,
    ident,
    EVFILT_USER,
    0,
    NOTE_TRIGGER,
    0,
    nullptr
  );

  return try_apply(change);
}


std::uint64_t poller::descriptor_key(int fd, std::int16_t filter) noexcept {
  return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(fd)) << 16) |
         static_cast<std::uint64_t>(static_cast<std::uint16_t>(filter));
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
    // Повторный запуск остановленного цикла работу не выполняет (окончательная остановка).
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
    // Эстафета: если поток покидает цикл с невыполненной работой (например, из-за
    // исключения в корутине), разбудим другого воркера для её обработки.
    if (!stopping_.load() && !ready_empty()) {
      poller_.notify_one();
    }
  }};

  std::vector<std::coroutine_handle<>> batch;
  batch.reserve(64);
  std::array<struct ::kevent, wait_event_limit> events;

  for (;;) {
    // 1. Таймеры, чей срок прошёл (заявка fired захватывается батчу).
    expire_timers(batch);

    // 2. Готовые корутины из общей очереди.
    drain_ready(batch);

    // 3. Возобновление (исключения покидают run(), хвост возвращается в очередь).
    resume_batch(batch);

    // 4. Проверка остановки.
    if (stopping_.load()) {
      // Эстафета остановки: события kqueue достаются первому обратившемуся
      // к очереди, поэтому уведомления stop()/raise_fatal() мог целиком
      // «съесть» один воркер, а остальные так и остались бы в kevent().
      // Уходящий поток перепробуждает всех: каждый раунд выводит из ожидания
      // хотя бы одного воркера, поэтому протокол завершается за конечное
      // число раундов без опоры на тайминги ядра.
      poller_.notify_all();
      break;
    }

    // 5. Отмечаемся «ложусь спать» и перепроверяем состояние: исключает потерю
    //    пробуждения при гонке с schedule()/arm_timer()/stop()/cancel из других
    //    потоков (счётчик и очередь согласуются через seq_cst/мьютекс).
    sleepers_.fetch_add(1);
    if (stopping_.load() || !ready_empty() || has_due_timer()) {
      sleepers_.fetch_sub(1);
      continue;
    }

    // 6. Таймаут — по голове кучи таймеров.
    struct ::timespec timeout_storage{};
    const struct ::timespec* timeout = next_timeout(timeout_storage);

    // 7. Ожидание событий ядра.
    int count = 0;
    slot.sleeping.store(true);
    try {
      count = poller_.wait(events.data(), static_cast<int>(events.size()), timeout);
    } catch (...) {
      slot.sleeping.store(false);
      sleepers_.fetch_sub(1);
      raise_fatal(); // Остановит цикл во всех потоках и сохранит ошибку.
      throw;
    }
    slot.sleeping.store(false);
    sleepers_.fetch_sub(1);

    // 8. Диспетчеризация событий дескрипторов (заявки delivered — в батч).
    collect_events(count, events.data(), batch);
  }

  // 9. Фатальный сбой ожидания: перебрасываем ошибку в каждом потоке run().
  if (std::exception_ptr fatal = fatal_error()) {
    std::rethrow_exception(fatal);
  }
}


void event_loop_impl::stop() noexcept {
  // Порядок важен: сначала флаг (воркеры перепроверяют его перед каждым
  // засыпанием), затем пробуждение всех зарегистрированных слотов. Регистрация
  // нового воркера сериализована с notify_all() мьютексом реестра, поэтому
  // воркер либо получит пробуждение, либо увидит флаг до блокировки.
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

  // Вызову с самого потока цикла пробуждение не нужно: воркеры перепроверяют
  // очередь перед каждым засыпанием. Внешний вызов — разбудим одного воркера,
  // если кто-то находится в окне ожидания (счётчик учитывает и тех, кто ещё
  // только готовится блокироваться, но уже перепроверил очередь).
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
    // Корутина выбросила: исключение покидает run() (контракт в стиле
    // Boost.Asio), а не начатый хвост батча возвращается в общую очередь.
    // Это доказуемо безопасно: каждая запись батча монопольно принадлежит
    // текущему потоку (заявка захвачена в take_waiter/expire_timers либо
    // извлечена из очереди), других владельцев возобновления нет.
    try {
      std::lock_guard lock(ready_mutex_);
      for (std::size_t rest = index + 1; rest < batch.size(); ++rest) {
        ready_.push_back(batch[rest]);
      }
    } catch (...) {
      // Раскрутка после bad_alloc: усугублять нельзя, работа будет потеряна.
    }
    throw;
  }

  batch.clear();
}


const struct ::timespec* event_loop_impl::next_timeout(struct ::timespec& storage) noexcept {
  std::chrono::steady_clock::time_point deadline{};
  {
    std::lock_guard lock(timers_mutex_);
    if (timers_.empty()) {
      return nullptr; // Таймеров нет — ждём до пробуждения.
    }
    deadline = timers_.next_deadline();
  }

  const auto remaining = deadline - std::chrono::steady_clock::now();
  if (remaining <= std::chrono::steady_clock::duration::zero()) {
    storage = ::timespec{.tv_sec = 0, .tv_nsec = 0};
    return &storage;
  }

  const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(remaining);
  const auto nanoseconds =
    std::chrono::duration_cast<std::chrono::nanoseconds>(remaining - seconds);
  storage.tv_sec = static_cast<decltype(storage.tv_sec)>(
    std::min<std::int64_t>(seconds.count(), max_wait_seconds)
  );
  storage.tv_nsec = static_cast<decltype(storage.tv_nsec)>(nanoseconds.count());
  return &storage;
}


void event_loop_impl::collect_events(
  int count,
  const struct ::kevent* events,
  std::vector<std::coroutine_handle<>>& batch
) {
  for (int i = 0; i < count; ++i) {
    const struct ::kevent& event = events[i];
    if (event.filter == EVFILT_USER) {
      continue; // Целевое пробуждение (schedule/stop/timer): цикл просто повторится.
    }
    // Изменения вносятся отдельными вызовами kevent без совмещения с eventlist,
    // поэтому диагностические EV_ERROR сюда появиться не могут. take_waiter
    // захватывает заявку и возвращает корутину только для актуальных событий.
    if (std::coroutine_handle<> coroutine = poller_.take_waiter(
          static_cast<int>(event.ident),
          event.filter,
          event.udata
        )
      ) {
      batch.push_back(coroutine);
    }
  }
}


void event_loop_impl::enqueue(std::coroutine_handle<> coroutine) noexcept {
  {
    std::lock_guard lock(ready_mutex_);
    ready_.push_back(coroutine);
  }
  // Будим одного воркера для обработки переочередки (отмена ожидания,
  // сработавший таймер и т.п.). Вызову с потока цикла лишнее пробуждение
  // безвредно: воркеры перепроверяют очередь перед каждым засыпанием.
  if (sleepers_.load() != 0) {
    poller_.notify_one();
  }
}


void event_loop_impl::raise_fatal() noexcept {
  {
    std::lock_guard lock(fatal_mutex_);
    if (!fatal_) {
      fatal_ = std::current_exception(); // Первый сбой выигрывает.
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
      // Повторная регистрация допустима только для зарегистрированного узла
      // (перенос на новый срок) либо свободного; узел с незабранным итогом
      // (fired/cancelled) переочередять нельзя — это породило бы второе
      // возобновление.
      throw logic_error("timer_node is re-armed before consuming the previous result");
    }

    try {
      timers_.erase(node);  // Перенос зарегистрированного узла на новый срок.
      timers_.push(node);
    } catch (...) {
      // Сильная гарантия push: куча не изменилась. Откатываем только фазу
      // свежей регистрации, узел остаётся не зарегистрированным.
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

  // Крючок отмены — вне блокировки кучи: синхронное срабатывание уже
  // остановленного токена вызовет cancel_timer, который возьмёт ту же
  // блокировку. При синхронном срабатывании арбитр решится в пользу
  // awaiter'а (in-window отмена), и arm_timer вернёт «возобновиться inline».
  if (token.stop_possible()) {
    node.cancel_hook.emplace(token, [this, &node] {
      cancel_timer(node);
    });
  }

  if (wake && sleepers_.load() != 0) {
    // Спящий воркер вычислил таймаут по прежней голове кучи: разбудим одного
    // для пересчёта. Ложные пробуждения безвредны — цикл перепроверит состояние.
    poller_.notify_one();
  }

  // Публикация приостановки — последний шаг: с этого момента любые
  // завершители (истечение срока, отмена) имеют право возобновить корутину,
  // а awaiter обязан вернуть из await_suspend тот же вердикт и не
  // прикасаться к фрейму.
  return !node.decided.exchange(true);
}


void event_loop_impl::cancel_timer(timer_node& node) noexcept {
  bool requeue = false;
  {
    std::lock_guard lock(timers_mutex_);
    switch (node.phase.load()) {
      case timer_node::phase::armed:
        // Срок не наступил: забираем возобновление себе, снимаем с кучи.
        // Отменитель, опоздавший к истёкшему узлу, сюда не попадает: такой
        // узел уже снят с кучи воркером (см. expire_timers).
        node.phase.store(timer_node::phase::cancelled);
        timers_.erase(node);
        requeue = true;
        break;
      case timer_node::phase::fired:
        // Заявка в батче воркера: помечаем желание отмены, корутину не трогаем.
        node.phase.store(timer_node::phase::fired_cancelled);
        break;
      default:
        // idle (не зарегистрирован/уже потреблён), cancelled, fired_cancelled
        // либо dead — ничего делать не нужно.
        break;
    }
  }

  if (requeue && node.decided.exchange(true)) {
    // Арбитр решён в пользу цикла: переочередка вне блокировки кучи;
    // await_resume увидит фазу cancelled и интерпретирует её как
    // conserv::cancelled_error. Иначе отмена случилась в окне регистрации —
    // корутину возобновит сам awaiter (inline).
    enqueue(node.coroutine);
  }
}


void event_loop_impl::release_timer(timer_node& node) noexcept {
  std::lock_guard lock(timers_mutex_);
  if (node.phase.load() == timer_node::phase::armed) {
    // Терминальная фаза: узел снят без возобновления — безопасно в деструкторе
    // awaiter'а. Узлы в fired/cancelled уже сняты с кучи и ожидают возобновления
    // в батче/очереди: их трогать нельзя (разрушение фрейма с ожидающим
    // возобновлением корутины — контрактное нарушение владельца).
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

  // Крючок отмены — вне блокировки реестра: синхронное срабатывание уже
  // остановленного токена вызовет cancel_fd, который возьмёт ту же
  // блокировку. При синхронном срабатывании арбитр решится в пользу
  // awaiter'а (in-window отмена), и arm_fd вернёт «возобновиться inline».
  if (token.stop_possible()) {
    waiter.cancel_hook.emplace(token, [this, &waiter, fd, filter] {
      cancel_fd(fd, filter, waiter);
    });
  }

  // Публикация приостановки — последний шаг (см. комментарий в arm_timer).
  return !waiter.decided.exchange(true);
}


void event_loop_impl::cancel_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  if (poller_.cancel(fd, filter, waiter)) {
    // Заявка наша: передаём право возобновления общей очереди. После этого
    // poller больше не участвует: событие (даже уже вычисленное ядром) будет
    // отброшено в take_waiter по фазе cancelled.
    enqueue(waiter.coroutine);
  }
}


void event_loop_impl::release_fd(int fd, std::int16_t filter, io_waiter& waiter) noexcept {
  poller_.release(fd, filter, waiter);
}


} // namespace conserv::detail
