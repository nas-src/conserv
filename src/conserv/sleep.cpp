module conserv;

import std;
import :awaitable;
import :event_loop_impl;
import :sleep;


namespace conserv {
namespace {


class sleep_awaiter {
public:
  explicit sleep_awaiter(std::chrono::milliseconds delay, std::stop_token token = {}) noexcept
    : delay_(delay)
    , token_(std::move(token)) {
  }

  sleep_awaiter(const sleep_awaiter&) = delete;
  sleep_awaiter& operator=(const sleep_awaiter&) = delete;

  ~sleep_awaiter() noexcept {
    if (loop_impl_ != nullptr) {
      loop_impl_->release_timer(node_);
    }
  }

  bool await_ready() const noexcept {
    return token_.stop_requested();
  }

  bool await_suspend(std::coroutine_handle<> coroutine) noexcept {
    try {
      auto& impl = detail::event_loop_impl::current();
      if (delay_ <= std::chrono::milliseconds::zero()) {
        impl.schedule(coroutine);
        return true; // Приостановиться и уступить место в ready_ очереди
      }

      loop_impl_ = &impl;
      node_.deadline = detail::timer_node::clock::now() + delay_;
      node_.coroutine = coroutine;
      return loop_impl_->arm_timer(node_, token_);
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

    if (node_.consume_result() == detail::wait_result::cancelled) {
      throw cancelled_error();
    }
  }

private:
  detail::event_loop_impl*  loop_impl_ = nullptr;
  std::chrono::milliseconds delay_;
  std::stop_token           token_;
  detail::timer_node        node_{};
  std::exception_ptr        arm_error_{};
};


} // namespace


awaitable<void> sleep(std::chrono::milliseconds ms) {
  auto token = co_await current_stop_token();
  co_await sleep_awaiter(ms, std::move(token));
}


} // namespace conserv
