module conserv;

import std;
import :semaphore;


namespace conserv {


semaphore_guard::semaphore_guard(semaphore& sem) noexcept
  : sem_(&sem) {
}


semaphore_guard::semaphore_guard(semaphore_guard&& rhs) noexcept
  : sem_(std::exchange(rhs.sem_, nullptr)) {
}


semaphore_guard::~semaphore_guard() {
  unlock();
}


semaphore_guard& semaphore_guard::operator=(semaphore_guard&& rhs) noexcept {
  if (this != &rhs) {
    unlock();
    sem_ = std::exchange(rhs.sem_, nullptr);
  }
  return *this;
}


void semaphore_guard::unlock() noexcept {
  if (auto* sem = std::exchange(sem_, nullptr)) {
    sem->release(1);
  }
}


semaphore::acquire_awaiter::~acquire_awaiter() noexcept {
  // Гарантируем потокобезопасное открепление узла под мьютексом до его разрушения
  // (например, при раскрутке стека или досрочном разрушении фрейма корутины).
  std::lock_guard lock(sem.mutex_);
  node.unlink();
}


bool semaphore::acquire_awaiter::await_ready() const noexcept {
  // Если токен уже отменён, не захватываем разрешение — сразу переходим в await_resume()
  // и выбрасываем conserv::cancelled_error.
  if (token.stop_requested()) {
    return true;
  }
  return sem.try_acquire();
}


bool semaphore::acquire_awaiter::await_suspend(std::coroutine_handle<> caller) {
  auto& current_loop = event_loop::current();

  {
    std::lock_guard lock(sem.mutex_);
    // Повторная проверка под мьютексом: разрешение могло освободиться в окне
    // между вызовом await_ready() и захватом блокировки.
    if (sem.count_ > 0) {
      --sem.count_;
      return false; // Продолжаем выполнение без приостановки.
    }

    node.loop = &current_loop;
    node.coroutine = caller;
    sem.waiters_.push_back(node);
  }

  // Регистрируем коллбэк отмены вне блокировки семафора: если токен уже
  // перешёл в состояние stop_requested(), коллбэк сработает синхронно прямо здесь,
  // вызовет cancel_waiter() и захватит арбитр decided.
  if (token.stop_possible()) {
    node.cancel_hook.emplace(token, [this] {
      sem.cancel_waiter(node);
    });
  }

  // Публикация приостановки — последний шаг.
  // Если release() или cancel_waiter() уже успели сработать в окне регистрации
  // (decided был false -> стал true), возвращаем false для немедленного inline-возобновления.
  return !node.decided.exchange(true);
}


void semaphore::acquire_awaiter::await_resume() {
  // Проверяем именно node.cancelled (а не только token.stop_requested()):
  // если release() успел передать разрешение раньше срабатывания отмены,
  // узел не помечается cancelled, чтобы не допустить утечки выданного разрешения.
  if (node.cancelled || (!node.is_linked() && node.loop == nullptr && token.stop_requested())) {
    throw cancelled_error();
  }
}


void semaphore::cancel_waiter(waiter_node& node) noexcept {
  {
    std::lock_guard lock(mutex_);
    if (!node.is_linked()) {
      // Узел уже извлечён вызовом release(): разрешение назначено этой корутине,
      // поэтому прерывать её отменой нельзя (иначе разрешение потеряется).
      return;
    }
    node.unlink();
    node.cancelled = true;
  }

  // Если приостановка уже опубликована (decided был true), планируем возобновление.
  // Если отмена случилась в окне регистрации (decided был false), корутину
  // возобновит сам await_suspend() inline.
  if (node.decided.exchange(true)) {
    node.loop->schedule(node.coroutine);
  }
}


semaphore::semaphore(std::ptrdiff_t initial_count)
  : count_(initial_count) {
  if (initial_count < 0) {
    throw invalid_argument("semaphore initial_count cannot be negative");
  }
}


awaitable<void> semaphore::acquire() {
  auto token = co_await current_stop_token();
  co_await acquire_awaiter{*this, std::move(token)};
}


awaitable<semaphore_guard> semaphore::acquire_scoped() {
  auto token = co_await current_stop_token();
  co_await acquire_awaiter{*this, std::move(token)};
  co_return semaphore_guard{*this};
}


bool semaphore::try_acquire() noexcept {
  std::lock_guard lock(mutex_);
  if (count_ > 0) {
    --count_;
    return true;
  }
  return false;
}


void semaphore::release(std::ptrdiff_t update) {
  if (update < 0) {
    throw invalid_argument("semaphore release update cannot be negative");
  }

  if (update == 0) {
    return;
  }

  // Локальный интрузивный список для переноса пробуждаемых корутин из-под мьютекса
  // без единой динамической аллокации памяти.
  intrusive_list<waiter_node> to_resume;
  {
    std::lock_guard lock(mutex_);
    while (update > 0 && !waiters_.empty()) {
      waiter_node& node = waiters_.front();
      waiters_.pop_front();
      to_resume.push_back(node);
      --update;
    }
    count_ += update;
  }

  // Возобновляем корутины строго после освобождения mutex_.
  while (!to_resume.empty()) {
    waiter_node& node = to_resume.front();
    to_resume.pop_front();
    if (node.decided.exchange(true)) {
      node.loop->schedule(node.coroutine);
    }
  }
}


std::ptrdiff_t semaphore::available() const noexcept {
  std::lock_guard lock(mutex_);
  return count_;
}


} // namespace conserv
