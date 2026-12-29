module conserv;

import std;
import :event_loop;
import :event_loop_impl;
import :with_stop_token;


namespace conserv {


event_loop& event_loop::current() {
  if (!current_) {
    throw logic_error("event_loop::current() called outside of event_loop::run()");
  }
  return *current_;
}


event_loop::event_loop()
  : impl_(std::make_unique<detail::event_loop_impl>()) {
}


event_loop::~event_loop() = default;


void event_loop::run() {
  event_loop* previous = current_;
  current_ = this;
  auto restore_current = scope_exit{[previous]() noexcept {
    current_ = previous;
  }};

  impl_->run();
}


void event_loop::stop() noexcept {
  impl_->stop();
}


void event_loop::spawn(task tsk) {
  impl_->spawn(std::move(tsk));
}


void event_loop::spawn(task tsk, std::stop_token token) {
  spawn(with_stop_token(std::move(tsk), std::move(token)));
}


void event_loop::schedule(std::coroutine_handle<> coroutine) {
  impl_->schedule(coroutine);
}


} // namespace conserv
