#include <gtest/gtest.h>

import std;
import conserv;

using namespace std::chrono_literals;
using conserv::task;
using conserv::awaitable;
using conserv::event_loop;
using conserv::sleep;
using conserv::cancelled_error;
using conserv::with_stop_token;

TEST(sleep_test, sleeps_for_at_least_requested_duration) {
  event_loop loop;
  constexpr auto delay = 40ms;
  std::chrono::milliseconds elapsed{0};

  auto tsk = [&]() -> task {
    const auto start = std::chrono::steady_clock::now();
    co_await sleep(delay);
    const auto end = std::chrono::steady_clock::now();

    elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();

  EXPECT_GE(elapsed, delay - 2ms);
}


TEST(sleep_test, zero_and_negative_duration_yields_to_ready_queue) {
  event_loop loop;
  std::vector<int> trace;

  auto tsk1 = [&]() -> task {
    trace.push_back(1);
    co_await sleep(0ms);
    trace.push_back(4);
    co_await sleep(-10ms);
    trace.push_back(5);
    event_loop::current().stop();
  };
  loop.spawn(tsk1());

  auto tsk2 = [&]() -> task {
    trace.push_back(2);
    co_return;
  };
  loop.spawn(tsk2());

  auto tsk3 = [&]() -> task {
    trace.push_back(3);
    co_return;
  };
  loop.spawn(tsk3());

  loop.run();

  const std::vector<int> expected{1, 2, 3, 4, 5};
  EXPECT_EQ(trace, expected);
}


TEST(sleep_test, multiple_timers_fire_in_chronological_order) {
  event_loop loop;
  std::vector<int> completion_order;
  std::atomic<int> remaining{3};

  auto timed_task = [&](int id, std::chrono::milliseconds delay) -> task {
    co_await sleep(delay);
    completion_order.push_back(id);
    if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      event_loop::current().stop();
    }
  };

  loop.spawn(timed_task(3, 70ms));
  loop.spawn(timed_task(1, 15ms));
  loop.spawn(timed_task(2, 40ms));

  loop.run();

  const std::vector<int> expected{1, 2, 3};
  EXPECT_EQ(completion_order, expected);
}


TEST(sleep_test, throws_logic_error_outside_event_loop) {
  auto coro = []() -> awaitable<void> {
    co_await sleep(10ms);
  }();

  auto awaiter = std::move(coro).operator co_await();
  awaiter.await_suspend(std::noop_coroutine()).resume();

  EXPECT_THROW(awaiter.await_resume(), std::logic_error);
}


TEST(sleep_test, works_across_multiple_worker_threads) {
  event_loop loop;
  constexpr int num_workers = 4;
  constexpr int num_timers  = 200;

  std::atomic<int> completed{0};
  std::mutex ids_mutex;
  std::set<std::thread::id> worker_ids;

  auto timer_worker = [](
    int index,
    std::atomic<int>& done,
    std::mutex& mtx,
    std::set<std::thread::id>& ids
  ) -> task {
    co_await sleep(std::chrono::milliseconds(5 + (index % 15)));

    {
      std::lock_guard lock(mtx);
      ids.insert(std::this_thread::get_id());
    }
    std::this_thread::sleep_for(100us);

    if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == num_timers) {
      event_loop::current().stop();
    }
  };

  for (int i = 0; i < num_timers; ++i) {
    loop.spawn(timer_worker(i, completed, ids_mutex, worker_ids));
  }

  std::vector<std::jthread> workers;
  workers.reserve(num_workers);
  for (int i = 0; i < num_workers; ++i) {
    workers.emplace_back([&] {
      loop.run();
    });
  }

  workers.clear();

  EXPECT_EQ(completed.load(), num_timers);
  EXPECT_GT(worker_ids.size(), 1);
}


TEST(sleep_test, throws_cancelled_error_immediately_when_token_already_stopped) {
  event_loop loop;
  std::stop_source stop_src;
  stop_src.request_stop();

  bool caught_cancelled = false;
  std::chrono::milliseconds elapsed{0};

  auto tsk = [&]() -> task {
    const auto start = std::chrono::steady_clock::now();
    try {
      co_await sleep(500ms);
    } catch (const cancelled_error&) {
      caught_cancelled = true;
    }
    const auto end = std::chrono::steady_clock::now();
    elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    event_loop::current().stop();
  };

  loop.spawn(with_stop_token(tsk(), stop_src.get_token()));
  loop.run();

  EXPECT_TRUE(caught_cancelled);
  EXPECT_LT(elapsed, 250ms);
}


TEST(sleep_test, cancels_in_flight_sleep_and_wakes_up_early) {
  event_loop loop;
  std::stop_source stop_src;

  bool caught_cancelled = false;
  std::chrono::milliseconds elapsed{0};

  auto main_tsk = [&]() -> task {
    const auto start = std::chrono::steady_clock::now();
    try {
      co_await sleep(1000ms);
    } catch (const cancelled_error&) {
      caught_cancelled = true;
    }
    const auto end = std::chrono::steady_clock::now();
    elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);
    event_loop::current().stop();
  };

  auto cancel_tsk = [&]() -> task {
    co_await sleep(20ms);
    stop_src.request_stop();
  };

  loop.spawn(with_stop_token(main_tsk(), stop_src.get_token()));
  loop.spawn(cancel_tsk());
  loop.run();

  EXPECT_TRUE(caught_cancelled);
  EXPECT_GE(elapsed, 10ms);
  EXPECT_LT(elapsed, 500ms);
}


TEST(sleep_test, propagates_stop_token_to_nested_awaitables) {
  event_loop loop;
  std::stop_source stop_src;
  bool inner_cancelled = false;

  auto inner_coro = [&]() -> awaitable<void> {
    try {
      co_await sleep(500ms);
    } catch (const cancelled_error&) {
      inner_cancelled = true;
      throw;
    }
  };

  auto outer_coro = [&]() -> task {
    EXPECT_THROW(co_await inner_coro(), cancelled_error);
    event_loop::current().stop();
  };

  loop.spawn(with_stop_token(outer_coro(), stop_src.get_token()));

  std::jthread canceller([&] {
    std::this_thread::sleep_for(20ms);
    stop_src.request_stop();
  });

  loop.run();
  canceller.join();

  EXPECT_TRUE(inner_cancelled);
}


TEST(sleep_test, concurrent_cancel_and_timer_expiration_race_is_safe) {
  event_loop loop;
  constexpr int num_workers = 4;
  constexpr int num_tasks = 200;

  std::atomic<int> finished{0};
  std::atomic<int> completed_count{0};
  std::atomic<int> cancelled_count{0};
  std::vector<std::stop_source> sources(num_tasks);

  auto race_worker = [](
    std::size_t index,
    std::atomic<int>& done,
    std::atomic<int>& completed,
    std::atomic<int>& cancelled
  ) -> task {
    try {
      co_await sleep(std::chrono::milliseconds(1 + (index % 10)));
      completed.fetch_add(1, std::memory_order_relaxed);
    } catch (const cancelled_error&) {
      cancelled.fetch_add(1, std::memory_order_relaxed);
    }

    if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == num_tasks) {
      event_loop::current().stop();
    }
  };

  for (std::size_t i = 0; i < num_tasks; ++i) {
    loop.spawn(with_stop_token(
      race_worker(i, finished, completed_count, cancelled_count),
      sources[i].get_token()
    ));
  }

  std::vector<std::jthread> workers;
  workers.reserve(num_workers);
  for (int i = 0; i < num_workers; ++i) {
    workers.emplace_back([&] {
      loop.run();
    });
  }

  std::jthread canceller([&] {
    for (std::size_t i = 0; i < num_tasks; ++i) {
      if (i % 2 == 0) {
        sources[i].request_stop();
      }
      if (i % 10 == 0) {
        std::this_thread::sleep_for(1ms);
      }
    }
  });

  canceller.join();
  workers.clear();

  EXPECT_EQ(finished.load(), num_tasks);
  EXPECT_EQ(completed_count.load() + cancelled_count.load(), num_tasks);
  EXPECT_GT(cancelled_count.load(), 0);
}
