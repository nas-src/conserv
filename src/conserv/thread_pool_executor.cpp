module conserv;

import std;
import :thread_pool_executor;


namespace conserv {


thread_pool_executor& thread_pool_executor::global() {
  static thread_pool_executor instance;
  return instance;
}


thread_pool_executor::thread_pool_executor(std::size_t thread_count) {
  if (thread_count == 0) {
    throw invalid_argument("blocking_pool thread_count must be greater than 0");
  }

  workers_.reserve(thread_count);
  for (std::size_t i = 0; i < thread_count; ++i) {
    workers_.emplace_back([this] {
      worker_loop();
    });
  }
}


thread_pool_executor::~thread_pool_executor() {
  {
    std::lock_guard lock(mutex_);
    stopped_ = true;
  }
  cv_.notify_all();
  workers_.clear();
}


std::size_t thread_pool_executor::thread_count() const noexcept {
  return workers_.size();
}


void thread_pool_executor::worker_loop() {
  while (true) {
    base_invokable_ptr task;
    {
      std::unique_lock lock(mutex_);
      cv_.wait(lock, [this] {
        return stopped_ || !tasks_.empty();
      });

      if (stopped_ && tasks_.empty()) {
        return;
      }

      task = std::move(tasks_.front());
      tasks_.pop();
    }
    task->invoke();
  }
}


void thread_pool_executor::enqueue(base_invokable_ptr task) {
  {
    std::lock_guard lock(mutex_);
    tasks_.push(std::move(task));
  }
  cv_.notify_one();
}


} // namespace conserv
