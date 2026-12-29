module;

#include <sys/event.h>
#include <signal.h>

module conserv;

import std;
import :signal_set;
import :event_loop_impl;


namespace conserv {
namespace {


class multi_signal_awaiter {
public:
  multi_signal_awaiter(std::span<const int> signals, std::stop_token token)
    : signals_(signals)
    , token_(std::move(token))
    , waiters_(signals.size()) {
  }

  multi_signal_awaiter(const multi_signal_awaiter&) = delete;
  multi_signal_awaiter& operator=(const multi_signal_awaiter&) = delete;

  ~multi_signal_awaiter() noexcept {
    if (loop_impl_ != nullptr) {
      for (std::size_t i = 0; i < armed_count_; ++i) {
        loop_impl_->release_fd(signals_[i], EVFILT_SIGNAL, waiters_[i]);
      }
    }
  }

  bool await_ready() const noexcept {
    return token_.stop_requested();
  }

  bool await_suspend(std::coroutine_handle<> caller) noexcept {
    try {
      loop_impl_ = &detail::event_loop_impl::current();

      for (std::size_t i = 0; i < signals_.size(); ++i) {
        waiters_[i].coroutine = caller;
        ++armed_count_;
        // Если хотя бы один сигнал сработал синхронно в окне регистрации,
        // дальше не регистрируем, а оставшиеся снимутся в деструкторе/после возобновления.
        if (!loop_impl_->arm_fd(signals_[i], EVFILT_SIGNAL, waiters_[i], token_)) {
          return false;
        }
      }
      return true;
    } catch (...) {
      arm_error_ = std::current_exception();
      return false;
    }
  }

  int await_resume() {
    if (arm_error_) {
      std::rethrow_exception(arm_error_);
    }

    int fired_signal = -1;
    bool any_cancelled = false;

    for (std::size_t i = 0; i < armed_count_; ++i) {
      const auto res = waiters_[i].consume_result();
      if (res == detail::wait_result::completed && fired_signal == -1) {
        fired_signal = signals_[i];
      } else if (res == detail::wait_result::cancelled) {
        any_cancelled = true;
      }
    }

    if (fired_signal != -1) {
      return fired_signal;
    }

    if (any_cancelled || token_.stop_requested()) {
      throw cancelled_error();
    }

    throw logic_error("signal_set::wait() resumed without a fired signal");
  }

private:
  std::span<const int>           signals_;
  std::stop_token                token_;
  detail::event_loop_impl*       loop_impl_ = nullptr;
  std::vector<detail::io_waiter> waiters_;
  std::size_t                    armed_count_ = 0;
  std::exception_ptr             arm_error_{};
};


} // namespace


signal_set::signal_set(std::initializer_list<int> signals)
  : signals_(signals) {

  if (signals_.empty()) {
    throw invalid_argument("signal_set requires at least one signal");
  }

  sigset_t mask{};
  sigemptyset(&mask);

  for (int sig : signals_) {
    if (sigaddset(&mask, sig) != 0) {
      throw invalid_argument("invalid signal number in signal_set");
    }
  }

  if (const int err = ::pthread_sigmask(SIG_BLOCK, &mask, &old_mask_); err != 0) {
    throw system_error(err, "pthread_sigmask(SIG_BLOCK) failed");
  }

  mask_installed_ = true;
}


signal_set::~signal_set() noexcept {
  if (mask_installed_) {
    ::pthread_sigmask(SIG_SETMASK, &old_mask_, nullptr);
  }
}


awaitable<int> signal_set::wait() {
  auto token = co_await current_stop_token();
  if (token.stop_requested()) {
    throw cancelled_error();
  }
  co_return co_await multi_signal_awaiter{signals_, std::move(token)};
}


} // namespace conserv
