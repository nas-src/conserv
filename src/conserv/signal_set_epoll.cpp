module;

#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
#include <cstdint>

module conserv;

import std;
import :signal_set;
import :event_loop_impl;


namespace conserv {
namespace {


class signal_fd_awaiter {
public:
  signal_fd_awaiter(int sfd, std::stop_token token) noexcept
    : sfd_(sfd)
    , token_(std::move(token)) {
  }

  signal_fd_awaiter(const signal_fd_awaiter&) = delete;
  signal_fd_awaiter& operator=(const signal_fd_awaiter&) = delete;

  ~signal_fd_awaiter() noexcept {
    if (loop_impl_ != nullptr) {
      loop_impl_->release_fd(sfd_, static_cast<std::int16_t>(EPOLLIN), waiter_);
    }
  }

  bool await_ready() const noexcept {
    return token_.stop_requested();
  }

  bool await_suspend(std::coroutine_handle<> caller) noexcept {
    try {
      loop_impl_ = &detail::event_loop_impl::current();
      waiter_.coroutine = caller;
      return loop_impl_->arm_fd(sfd_, static_cast<std::int16_t>(EPOLLIN), waiter_, token_);
    } catch (...) {
      arm_error_ = std::current_exception();
      return false;
    }
  }

  void await_resume() {
    if (arm_error_) {
      std::rethrow_exception(arm_error_);
    }

    if (token_.stop_requested()) {
      throw cancelled_error();
    }

    if (waiter_.consume_result() == detail::wait_result::cancelled) {
      throw cancelled_error();
    }
  }

private:
  int                      sfd_;
  std::stop_token          token_;
  detail::event_loop_impl* loop_impl_ = nullptr;
  detail::io_waiter        waiter_;
  std::exception_ptr       arm_error_;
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

  sigset_t mask{};
  sigemptyset(&mask);
  for (int sig : signals_) {
    sigaddset(&mask, sig);
  }

  const int sfd = ::signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
  if (sfd < 0) {
    throw system_error(errno, "signalfd() failed");
  }

  scope_exit close_sfd([sfd]() noexcept {
    ::close(sfd);
  });

  while (true) {
    ::signalfd_siginfo info{};
    const ssize_t n = ::read(sfd, &info, sizeof(info));
    if (n == static_cast<ssize_t>(sizeof(info))) {
      co_return static_cast<int>(info.ssi_signo);
    }

    if (n < 0 && errno == EINTR) {
      continue;
    }

    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      co_await signal_fd_awaiter{sfd, token};
      continue;
    }

    throw system_error(errno, "signalfd read() failed");
  }
}


} // namespace conserv
