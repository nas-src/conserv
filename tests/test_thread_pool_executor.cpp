#include <gtest/gtest.h>

import std;
import conserv;

using namespace std::chrono_literals;
using conserv::task;
using conserv::event_loop;
using conserv::thread_pool_executor;


TEST(thread_pool_executor_test, executes_on_pool_thread_and_returns_value) {
  event_loop loop;
  thread_pool_executor pool(2);

  std::thread::id loop_thread_id{};
  std::thread::id worker_thread_id{};
  std::thread::id resumed_thread_id{};
  std::unique_ptr<int> result_ptr;

  auto tsk = [&]() -> task {
    loop_thread_id = std::this_thread::get_id();

    result_ptr = co_await pool.submit([&](int a, int b) {
      worker_thread_id = std::this_thread::get_id();
      return std::make_unique<int>(a + b);
    }, 17, 25);

    resumed_thread_id = std::this_thread::get_id();
    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();

  ASSERT_NE(result_ptr, nullptr);
  EXPECT_EQ(*result_ptr, 42);
  EXPECT_NE(worker_thread_id, std::thread::id{});
  EXPECT_NE(worker_thread_id, loop_thread_id);
  EXPECT_EQ(resumed_thread_id, loop_thread_id);
}


TEST(thread_pool_executor_test, supports_void_and_reference_return_types) {
  event_loop loop;
  thread_pool_executor pool(2);

  int shared_value = 10;
  bool void_ran = false;

  auto tsk = [&]() -> task {
    // 1. Возврат void + передача аргумента через std::ref
    co_await pool.submit([](int& target) {
      target += 5;
    }, std::ref(shared_value));
    void_ran = true;

    // 2. Возврат lvalue-ссылки T&
    int& ref = co_await pool.submit([&]() -> int& {
      return shared_value;
    });
    ref *= 2;

    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();

  EXPECT_TRUE(void_ran);
  EXPECT_EQ(shared_value, 30);
}


TEST(thread_pool_executor_test, propagates_exceptions_to_caller_coroutine) {
  event_loop loop;
  thread_pool_executor pool(2);
  std::string caught_message;

  auto tsk = [&]() -> task {
    try {
      co_await pool.submit([]() -> int {
        throw std::runtime_error("worker failure");
      });
    } catch (const std::runtime_error& ex) {
      caught_message = ex.what();
    }

    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();

  EXPECT_EQ(caught_message, "worker failure");
}


TEST(thread_pool_executor_test, parallel_execution_across_workers) {
  event_loop loop;
  constexpr std::size_t num_workers = 4;
  constexpr int num_tasks = 16;

  thread_pool_executor pool(num_workers);
  std::atomic<int> completed{0};
  std::mutex active_mutex;
  std::condition_variable active_cv;
  int active = 0;
  int max_active = 0;
  std::set<std::thread::id> worker_ids;

  auto worker_coro = [](
    thread_pool_executor& exec,
    int task_index,
    std::atomic<int>& done,
    std::mutex& mtx,
    std::condition_variable& cv,
    int& active_count,
    int& max_active_count,
    std::set<std::thread::id>& ids
  ) -> task {
    int res = co_await exec.submit([&, task_index]() {
      {
        std::unique_lock lock(mtx);
        ids.insert(std::this_thread::get_id());
        ++active_count;
        max_active_count = std::max(max_active_count, active_count);
        cv.notify_all();
        cv.wait_for(lock, 200ms, [&] {
          return max_active_count >= 2;
        });
        --active_count;
      }
      return task_index * 2;
    });

    EXPECT_EQ(res, task_index * 2);

    if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == num_tasks) {
      event_loop::current().stop();
    }
  };

  for (int i = 0; i < num_tasks; ++i) {
    loop.spawn(worker_coro(
      pool,
      i,
      completed,
      active_mutex,
      active_cv,
      active,
      max_active,
      worker_ids
    ));
  }

  loop.run();

  EXPECT_EQ(completed.load(), num_tasks);
  EXPECT_GT(max_active, 1);
  EXPECT_GT(worker_ids.size(), 1u);
}


TEST(thread_pool_executor_test, global_pool_works) {
  event_loop loop;
  int answer = 0;

  auto tsk = [&]() -> task {
    answer = co_await thread_pool_executor::global().submit([] {
      return 123;
    });
    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();

  EXPECT_EQ(answer, 123);
}
