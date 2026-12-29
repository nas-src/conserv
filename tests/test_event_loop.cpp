#include <gtest/gtest.h>

import std;
import conserv;

using namespace std::chrono_literals;
using conserv::task;
using conserv::awaitable;
using conserv::event_loop;


namespace {


struct lifetime_tracker {
  std::atomic<int>& alive_count;

  explicit lifetime_tracker(std::atomic<int>& count) noexcept
    : alive_count(count) {
    alive_count.fetch_add(1);
  }

  lifetime_tracker(const lifetime_tracker&) = delete;
  lifetime_tracker& operator=(const lifetime_tracker&) = delete;

  ~lifetime_tracker() {
    alive_count.fetch_sub(1);
  }
};


} // namespace


TEST(task_test, lazy_execution_and_destruction_without_spawn) {
  std::atomic<int> alive{0};
  bool started = false;

  auto make_task = [&]() -> task {
    lifetime_tracker guard(alive);
    started = true;
    co_return;
  };

  {
    task t = make_task();
    EXPECT_FALSE(started);
  }

  EXPECT_FALSE(started);
  EXPECT_EQ(alive.load(), 0);
}


TEST(task_test, move_and_release_semantics) {
  bool executed = false;

  auto make_task = [&]() -> task {
    executed = true;
    co_return;
  };

  task t1 = make_task();
  task t2 = std::move(t1);

  EXPECT_FALSE(static_cast<bool>(t1.release()));

  event_loop loop;
  loop.spawn(std::move(t2));
  loop.spawn([](event_loop& l) -> task {
    l.stop();
    co_return;
  }(loop));

  loop.run();
  EXPECT_TRUE(executed);
}


TEST(event_loop_test, current_throws_outside_run) {
  EXPECT_THROW(event_loop::current(), std::logic_error);
}


TEST(event_loop_test, current_returns_active_loop_inside_task) {
  event_loop loop;
  event_loop* observed_loop = nullptr;

  auto tsk = [&]() -> task {
    observed_loop = &event_loop::current();
    event_loop::current().stop();
    co_return;
  };

  loop.spawn(tsk());
  loop.run();

  EXPECT_EQ(observed_loop, &loop);
  EXPECT_THROW(event_loop::current(), std::logic_error);
}


TEST(event_loop_test, executes_multiple_tasks_in_order_and_cleans_up_frame) {
  event_loop loop;
  std::atomic<int> alive{0};
  std::vector<int> execution_order;

  auto job = [&](int id) -> task {
    lifetime_tracker guard(alive);
    execution_order.push_back(id);
    co_return;
  };

  loop.spawn(job(1));
  loop.spawn(job(2));
  loop.spawn(job(3));
  auto tsk = [&]() -> task {
    event_loop::current().stop();
    co_return;
  };

  loop.spawn(tsk());
  loop.run();

  ASSERT_EQ(execution_order.size(), 3);
  EXPECT_EQ(execution_order[0], 1);
  EXPECT_EQ(execution_order[1], 2);
  EXPECT_EQ(execution_order[2], 3);
  EXPECT_EQ(alive.load(), 0);
}


TEST(event_loop_test, stop_from_external_thread_wakes_up_blocked_loop) {
  event_loop loop;
  std::latch loop_started{1};

  auto starter = [&]() -> task {
    loop_started.count_down();
    co_return;
  };
  loop.spawn(starter());

  std::jthread worker([&] {
    loop.run();
  });

  loop_started.wait();
  loop.stop();
  worker.join();
}


TEST(event_loop_test, spawn_from_external_thread_wakes_up_loop) {
  event_loop loop;
  std::atomic<int> counter{0};
  constexpr int total_tasks = 50;
  std::latch loop_started{1};

  auto starter = [&]() -> task {
    loop_started.count_down();
    co_return;
  };
  loop.spawn(starter());

  std::jthread runner([&] {
    loop.run();
  });

  loop_started.wait();

  auto worker_coro = [](std::atomic<int>& cnt) -> task {
    if (cnt.fetch_add(1, std::memory_order_relaxed) + 1 == total_tasks) {
      event_loop::current().stop();
    }
    co_return;
  };

  for (int i = 0; i < total_tasks; ++i) {
    loop.spawn(worker_coro(counter));
  }

  runner.join();
  EXPECT_EQ(counter.load(), total_tasks);
}


TEST(event_loop_test, multi_threaded_run_distributes_work_and_stops_cleanly) {
  event_loop loop;
  constexpr int num_workers = 4;
  constexpr int total_tasks = 1000;

  std::atomic<int> completed{0};
  std::mutex threads_mutex;
  std::set<std::thread::id> worker_ids;

  auto worker_coro = [](
    std::atomic<int>& done,
    std::mutex& mtx,
    std::set<std::thread::id>& ids
  ) -> task {
    {
      std::lock_guard lock(mtx);
      ids.insert(std::this_thread::get_id());
    }
    std::this_thread::sleep_for(100us);

    if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == total_tasks) {
      event_loop::current().stop();
    }
    co_return;
  };

  for (int i = 0; i < total_tasks; ++i) {
    loop.spawn(worker_coro(completed, threads_mutex, worker_ids));
  }

  std::vector<std::jthread> workers;
  workers.reserve(num_workers);
  for (int i = 0; i < num_workers; ++i) {
    workers.emplace_back([&] {
      loop.run();
    });
  }

  workers.clear();

  EXPECT_EQ(completed.load(), total_tasks);
  EXPECT_GT(worker_ids.size(), 1);
}


TEST(event_loop_test, unexecuted_tasks_are_destroyed_on_loop_destruction) {
  std::atomic<int> alive{0};

  {
    event_loop loop;
    auto tsk1 = [&]() -> task {
      lifetime_tracker guard(alive);
      co_return;
    };
    loop.spawn(tsk1());
    auto tsk2 = [&]() -> task {
      lifetime_tracker guard(alive);
      co_return;
    };
    loop.spawn(tsk2());
  }

  EXPECT_EQ(alive.load(), 0);
}
