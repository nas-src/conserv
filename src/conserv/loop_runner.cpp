module conserv;

import std;
import :loop_runner;


namespace conserv {


loop_runner::loop_runner(event_loop& loop, std::size_t thread_count)
  : loop_(loop) {
  if (thread_count == 0) {
    throw invalid_argument("loop_runner thread_count must be greater than 0");
  }

  workers_.reserve(thread_count);
  for (std::size_t i = 0; i < thread_count; ++i) {
    workers_.emplace_back([this] {
      try {
        loop_.run();
      } catch (...) {
        std::lock_guard lock(exception_mutex_);
        if (!exception_) {
          exception_ = std::current_exception();
        }
        loop_.stop();
      }
    });
  }
}


loop_runner::~loop_runner() {
  loop_.stop();
  workers_.clear();
}


std::size_t loop_runner::thread_count() const noexcept {
  return workers_.size();
}


void loop_runner::wait() {
  workers_.clear();

  std::lock_guard lock(exception_mutex_);
  if (exception_) {
    std::rethrow_exception(exception_);
  }
}


} // namespace conserv
