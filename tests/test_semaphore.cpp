#include <gtest/gtest.h>

import std;
import conserv;

using namespace std::chrono_literals;
using conserv::task;
using conserv::event_loop;
using conserv::loop_runner;
using conserv::semaphore;
using conserv::semaphore_guard;
using conserv::sleep;


TEST(semaphore_test, constructor_and_validation) {
  EXPECT_THROW(semaphore(-1), std::invalid_argument);

  semaphore default_sem;
  EXPECT_EQ(default_sem.available(), 0);

  semaphore sem(5);
  EXPECT_EQ(sem.available(), 5);
  EXPECT_THROW(sem.release(-1), std::invalid_argument);

  // release(0) не меняет счётчик
  sem.release(0);
  EXPECT_EQ(sem.available(), 5);
}


TEST(semaphore_test, try_acquire_and_release) {
  semaphore sem(2);

  EXPECT_TRUE(sem.try_acquire());
  EXPECT_EQ(sem.available(), 1);

  EXPECT_TRUE(sem.try_acquire());
  EXPECT_EQ(sem.available(), 0);

  EXPECT_FALSE(sem.try_acquire());
  EXPECT_EQ(sem.available(), 0);

  sem.release(2);
  EXPECT_EQ(sem.available(), 2);
}


TEST(semaphore_test, acquire_suspends_and_wakes_in_fifo_order) {
  event_loop loop;
  semaphore sem(0);
  std::vector<int> wake_order;

  auto waiter = [&](int id) -> task {
    co_await sem.acquire();
    wake_order.push_back(id);
  };

  loop.spawn(waiter(1));
  loop.spawn(waiter(2));
  loop.spawn(waiter(3));

  auto tsk = [&]() -> task {
    // Даём всем трём корутинам дойти до co_await sem.acquire() и встать в очередь
    co_await sleep(0ms);

    // Будим первого
    sem.release(1);
    co_await sleep(0ms);
    EXPECT_EQ(wake_order, (std::vector<int>{1}));

    // Будим оставшихся двоих одним вызовом release(2)
    sem.release(2);
    co_await sleep(0ms);
    EXPECT_EQ(wake_order, (std::vector<int>{1, 2, 3}));
    EXPECT_EQ(sem.available(), 0);

    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();

  const std::vector<int> expected{1, 2, 3};
  EXPECT_EQ(wake_order, expected);
}


TEST(semaphore_test, acquire_scoped_raii_and_move_semantics) {
  event_loop loop;
  semaphore sem(1);

  auto tsk = [&]() -> task {
    // 1. Обычный выход из области видимости + перемещение гарда
    {
      semaphore_guard empty_guard;
      EXPECT_FALSE(empty_guard.owns_lock());

      auto guard1 = co_await sem.acquire_scoped();
      EXPECT_TRUE(guard1.owns_lock());
      EXPECT_EQ(sem.available(), 0);

      semaphore_guard guard2 = std::move(guard1);
      EXPECT_FALSE(guard1.owns_lock());
      EXPECT_TRUE(guard2.owns_lock());
      EXPECT_EQ(sem.available(), 0);
    }
    EXPECT_EQ(sem.available(), 1);

    // 2. Освобождение при выбросе исключения
    try {
      auto guard = co_await sem.acquire_scoped();
      EXPECT_EQ(sem.available(), 0);
      throw std::runtime_error("test exception");
    } catch (const std::runtime_error&) {
      // Исключение перехвачено, разрешение должно уже вернуться
    }
    EXPECT_EQ(sem.available(), 1);

    // 3. Досрочный unlock()
    {
      auto guard = co_await sem.acquire_scoped();
      EXPECT_EQ(sem.available(), 0);
      guard.unlock();
      EXPECT_FALSE(guard.owns_lock());
      EXPECT_EQ(sem.available(), 1);

      // Повторный unlock() безопасен
      guard.unlock();
      EXPECT_EQ(sem.available(), 1);
    }

    event_loop::current().stop();
  };
  loop.spawn(tsk());
  loop.run();
}


TEST(semaphore_test, limits_concurrency_in_multi_threaded_loop_runner) {
  constexpr std::ptrdiff_t max_concurrent = 3;
  constexpr int total_tasks = 50;

  event_loop loop;
  semaphore sem(max_concurrent);

  std::atomic<std::ptrdiff_t> active_count{0};
  std::atomic<std::ptrdiff_t> max_observed{0};
  std::atomic<int> completed{0};

  auto worker_coro = [](
    semaphore& target_sem,
    std::atomic<std::ptrdiff_t>& active,
    std::atomic<std::ptrdiff_t>& observed,
    std::atomic<int>& done
  ) -> task {
    auto guard = co_await target_sem.acquire_scoped();

    const auto current = active.fetch_add(1, std::memory_order_acq_rel) + 1;
    auto prev_max = observed.load(std::memory_order_relaxed);
    while (current > prev_max && !observed.compare_exchange_weak(prev_max, current)) {}

    co_await sleep(2ms);

    active.fetch_sub(1, std::memory_order_acq_rel);

    if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == total_tasks) {
      event_loop::current().stop();
    }
  };

  for (int i = 0; i < total_tasks; ++i) {
    loop.spawn(worker_coro(sem, active_count, max_observed, completed));
  }

  loop_runner runner(loop, 4);
  runner.wait();

  EXPECT_EQ(completed.load(), total_tasks);
  EXPECT_EQ(active_count.load(), 0);
  EXPECT_LE(max_observed.load(), max_concurrent);
  EXPECT_EQ(sem.available(), max_concurrent);
}


TEST(semaphore_test, release_from_external_thread_wakes_up_coroutine) {
  event_loop loop;
  semaphore sem(0);
  bool resumed = false;
  std::latch waiter_entered{1};

  auto tsk = [&]() -> task {
    waiter_entered.count_down();
    co_await sem.acquire();
    resumed = true;
    event_loop::current().stop();
  };
  loop.spawn(tsk());

  std::jthread releaser([&] {
    waiter_entered.wait();
    sem.release(1);
  });

  loop.run();

  EXPECT_TRUE(resumed);
  EXPECT_EQ(sem.available(), 0);
}


TEST(semaphore_test, guard_move_assignment) {
  semaphore sem1(1);
  semaphore sem2(1);

  ASSERT_TRUE(sem1.try_acquire());
  ASSERT_TRUE(sem2.try_acquire());

  semaphore_guard g1(sem1);
  semaphore_guard g2(sem2);

  // Присваивание поверх активного гарда освобождает sem1
  g1 = std::move(g2);
  EXPECT_EQ(sem1.available(), 1);
  EXPECT_EQ(sem2.available(), 0);
  EXPECT_TRUE(g1.owns_lock());
  EXPECT_FALSE(g2.owns_lock());

  // Самоприсваивание не освобождает разрешение.
  // Присваивание через отдельную функцию не вызывает предупреждения -Wself-move.
  auto self_move_assign = [](semaphore_guard& target, semaphore_guard& source) {
    target = std::move(source);
  };
  self_move_assign(g1, g1);
  EXPECT_EQ(sem2.available(), 0);
  EXPECT_TRUE(g1.owns_lock());

  g1.unlock();
  EXPECT_EQ(sem2.available(), 1);
}


TEST(semaphore_test, cancellation_via_stop_token) {
  semaphore sem(1);
  event_loop loop;
  std::stop_source stop_src;
  bool pre_stopped_checked = false;
  bool cancelled_caught = false;
  bool second_woken = false;

  // 1. Именованная лямбда живёт на стеке до конца теста (безопасно для захватов [&] в корутине)
  auto pre_stopped_coro = [&]() -> task {
    EXPECT_THROW(co_await sem.acquire(), conserv::cancelled_error);
    EXPECT_EQ(sem.available(), 1);
    pre_stopped_checked = true;
  };

  {
    std::stop_source pre_stopped;
    pre_stopped.request_stop();
    loop.spawn(conserv::with_stop_token(pre_stopped_coro(), pre_stopped.get_token()));
  }

  auto cancelled_coro = [&]() -> task {
    try {
      co_await sem.acquire();
    } catch (const conserv::cancelled_error&) {
      cancelled_caught = true;
    }
  };

  auto second_coro = [&]() -> task {
    co_await sem.acquire();
    second_woken = true;
    event_loop::current().stop();
  };

  auto controller = [&]() -> task {
    co_await sleep(0ms);
    EXPECT_TRUE(pre_stopped_checked);

    EXPECT_TRUE(sem.try_acquire());

    loop.spawn(conserv::with_stop_token(cancelled_coro(), stop_src.get_token()));
    loop.spawn(second_coro());

    co_await sleep(0ms);
    stop_src.request_stop();
    co_await sleep(0ms);
    EXPECT_TRUE(cancelled_caught);
    EXPECT_FALSE(second_woken);

    sem.release(1);
  };

  loop.spawn(controller());
  loop.run();

  EXPECT_TRUE(pre_stopped_checked);
  EXPECT_TRUE(cancelled_caught);
  EXPECT_TRUE(second_woken);
  EXPECT_EQ(sem.available(), 0);
}


TEST(semaphore_test, cancellation_and_release_stress_no_permit_leak) {
  constexpr std::ptrdiff_t initial_permits = 2;
  constexpr int total_tasks = 200;

  event_loop loop;
  semaphore sem(initial_permits);
  std::atomic<int> finished{0};

  auto worker_coro = [](
    semaphore& target_sem,
    std::atomic<int>& done,
    int task_index
  ) -> task {
    std::stop_source src;
    std::jthread canceller([&src, task_index] {
      if (task_index % 2 == 0) {
        std::this_thread::sleep_for(1ms);
        src.request_stop();
      }
    });

    try {
      auto guard = co_await conserv::with_stop_token(target_sem.acquire_scoped(), src.get_token());
      co_await sleep(1ms);
    } catch (const conserv::cancelled_error&) {
      // Штатная отмена
    }

    if (done.fetch_add(1, std::memory_order_acq_rel) + 1 == total_tasks) {
      event_loop::current().stop();
    }
  };

  for (int i = 0; i < total_tasks; ++i) {
    loop.spawn(worker_coro(sem, finished, i));
  }

  loop_runner runner(loop, 4);
  runner.wait();

  EXPECT_EQ(finished.load(), total_tasks);
  EXPECT_EQ(sem.available(), initial_permits);
}
