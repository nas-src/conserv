#include <gtest/gtest.h>

import std;
import conserv;

using namespace std::chrono_literals;
using conserv::awaitable;
using conserv::cancelled_error;
using conserv::event_loop;
using conserv::sleep;
using conserv::task;
using conserv::timeout_error;
using conserv::with_stop_token;
using conserv::with_timeout;


TEST(with_timeout_test, completes_and_returns_value_before_timeout) {
  event_loop loop;
  int result = 0;

  auto fast_op = []() -> awaitable<int> {
    co_await sleep(10ms);
    co_return 42;
  };

  auto root = [&]() -> task {
    result = co_await with_timeout(fast_op(), 500ms);
    event_loop::current().stop();
  };

  loop.spawn(root());
  loop.run();

  EXPECT_EQ(result, 42);
}


TEST(with_timeout_test, completes_void_operation_before_timeout) {
  event_loop loop;
  bool completed = false;

  auto fast_void_op = [&]() -> awaitable<void> {
    co_await sleep(10ms);
    completed = true;
  };

  auto root = [&]() -> task {
    co_await with_timeout(fast_void_op(), 500ms);
    event_loop::current().stop();
  };

  loop.spawn(root());
  loop.run();

  EXPECT_TRUE(completed);
}


TEST(with_timeout_test, throws_timeout_error_when_operation_exceeds_deadline) {
  event_loop loop;
  bool caught_timeout = false;
  bool inner_cancelled = false;
  std::chrono::milliseconds elapsed{0};

  auto slow_op = [&]() -> awaitable<int> {
    try {
      co_await sleep(1000ms);
      co_return 1;
    } catch (const cancelled_error&) {
      inner_cancelled = true;
      throw;
    }
  };

  auto root = [&]() -> task {
    const auto start = std::chrono::steady_clock::now();
    try {
      (void)co_await with_timeout(slow_op(), 25ms);
    } catch (const timeout_error&) {
      caught_timeout = true;
    }
    const auto end = std::chrono::steady_clock::now();
    elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    event_loop::current().stop();
  };

  loop.spawn(root());
  loop.run();

  EXPECT_TRUE(caught_timeout);
  EXPECT_TRUE(inner_cancelled);
  EXPECT_GE(elapsed, 15ms);
  EXPECT_LT(elapsed, 500ms);
}


TEST(with_timeout_test, parent_cancellation_throws_cancelled_error_instead_of_timeout) {
  event_loop loop;
  std::stop_source stop_src;
  bool caught_cancelled = false;
  bool caught_timeout = false;

  auto slow_op = []() -> awaitable<void> {
    co_await sleep(1000ms);
  };

  auto root = [&]() -> task {
    try {
      co_await with_timeout(slow_op(), 500ms);
    } catch (const timeout_error&) {
      caught_timeout = true;
    } catch (const cancelled_error&) {
      caught_cancelled = true;
    }
    event_loop::current().stop();
  };

  auto canceller = [&]() -> task {
    co_await sleep(20ms);
    stop_src.request_stop();
  };

  loop.spawn(with_stop_token(root(), stop_src.get_token()));
  loop.spawn(canceller());
  loop.run();

  EXPECT_TRUE(caught_cancelled);
  EXPECT_FALSE(caught_timeout);
}


TEST(with_timeout_test, throws_cancelled_error_immediately_when_parent_already_stopped) {
  event_loop loop;
  std::stop_source stop_src;
  stop_src.request_stop();

  bool caught_cancelled = false;
  bool op_started = false;

  auto op = [&]() -> awaitable<void> {
    op_started = true;
    co_await sleep(100ms);
  };

  auto root = [&]() -> task {
    try {
      co_await with_timeout(op(), 500ms);
    } catch (const cancelled_error&) {
      caught_cancelled = true;
    }
    event_loop::current().stop();
  };

  loop.spawn(with_stop_token(root(), stop_src.get_token()));
  loop.run();

  EXPECT_TRUE(caught_cancelled);
  EXPECT_FALSE(op_started);
}


TEST(with_timeout_test, zero_or_negative_timeout_throws_timeout_error) {
  event_loop loop;
  bool caught_zero = false;
  bool caught_negative = false;

  auto dummy_op = []() -> awaitable<void> {
    co_return;
  };

  auto root = [&]() -> task {
    try {
      co_await with_timeout(dummy_op(), 0ms);
    } catch (const timeout_error&) {
      caught_zero = true;
    }

    try {
      co_await with_timeout(dummy_op(), -10ms);
    } catch (const timeout_error&) {
      caught_negative = true;
    }

    event_loop::current().stop();
  };

  loop.spawn(root());
  loop.run();

  EXPECT_TRUE(caught_zero);
  EXPECT_TRUE(caught_negative);
}


TEST(with_timeout_test, propagates_user_exception_from_inner_operation) {
  event_loop loop;
  bool caught_runtime = false;

  auto failing_op = []() -> awaitable<int> {
    co_await sleep(10ms);
    throw std::runtime_error("boom");
  };

  auto root = [&]() -> task {
    try {
      (void)co_await with_timeout(failing_op(), 500ms);
    } catch (const std::runtime_error& ex) {
      caught_runtime = (std::string_view(ex.what()) == "boom");
    }
    event_loop::current().stop();
  };

  loop.spawn(root());
  loop.run();

  EXPECT_TRUE(caught_runtime);
}


TEST(with_timeout_test, multi_threaded_stress_race_between_completion_and_timeout) {
  event_loop loop;
  constexpr int num_workers = 4;
  constexpr int num_tasks = 200;

  std::atomic<int> finished{0};
  std::atomic<int> succeeded{0};
  std::atomic<int> timed_out{0};

  auto worker_task = [&](int i) -> task {
    const auto work_time = std::chrono::milliseconds(2 + (i % 49));
    try {
      co_await with_timeout(sleep(work_time), 25ms);
      succeeded.fetch_add(1, std::memory_order_relaxed);
    } catch (const timeout_error&) {
      timed_out.fetch_add(1, std::memory_order_relaxed);
    }

    if (finished.fetch_add(1, std::memory_order_acq_rel) + 1 == num_tasks) {
      event_loop::current().stop();
    }
  };

  for (int i = 0; i < num_tasks; ++i) {
    loop.spawn(worker_task(i));
  }

  std::vector<std::jthread> workers;
  workers.reserve(num_workers);
  for (int i = 0; i < num_workers; ++i) {
    workers.emplace_back([&] {
      loop.run();
    });
  }

  workers.clear();

  EXPECT_EQ(finished.load(), num_tasks);
  EXPECT_EQ(succeeded.load() + timed_out.load(), num_tasks);
  EXPECT_GT(succeeded.load(), 0);
  EXPECT_GT(timed_out.load(), 0);
}
