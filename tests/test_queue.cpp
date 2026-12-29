#include <gtest/gtest.h>

import std;
import conserv;

using namespace std::chrono_literals;
using conserv::task;
using conserv::event_loop;
using conserv::loop_runner;
using conserv::queue;
using conserv::sleep;


TEST(queue_test, unbounded_try_put_and_try_get) {
  queue<std::unique_ptr<int>> q;

  EXPECT_EQ(q.max_size(), 0u);
  EXPECT_TRUE(q.empty());
  EXPECT_EQ(q.size(), 0u);
  EXPECT_FALSE(q.is_closed());
  EXPECT_EQ(q.try_get(), std::nullopt);

  EXPECT_TRUE(q.try_put(std::make_unique<int>(10)));
  EXPECT_TRUE(q.try_put(std::make_unique<int>(20)));
  EXPECT_TRUE(q.try_put(std::make_unique<int>(30)));

  EXPECT_FALSE(q.empty());
  EXPECT_EQ(q.size(), 3u);

  auto first = q.try_get();
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(**first, 10);

  auto second = q.try_get();
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(**second, 20);

  auto third = q.try_get();
  ASSERT_TRUE(third.has_value());
  EXPECT_EQ(**third, 30);

  EXPECT_TRUE(q.empty());
  EXPECT_EQ(q.try_get(), std::nullopt);
}


TEST(queue_test, bounded_try_put_respects_max_size) {
  queue<int> q(2);

  EXPECT_EQ(q.max_size(), 2u);
  EXPECT_TRUE(q.try_put(1));
  EXPECT_TRUE(q.try_put(2));
  EXPECT_FALSE(q.try_put(3)); // Очередь заполнена
  EXPECT_EQ(q.size(), 2u);

  EXPECT_EQ(q.try_get(), 1);
  EXPECT_TRUE(q.try_put(3));
  EXPECT_EQ(q.try_get(), 2);
  EXPECT_EQ(q.try_get(), 3);
  EXPECT_TRUE(q.empty());
}


TEST(queue_test, async_get_suspends_until_item_arrives) {
  event_loop loop;
  queue<std::string> q;
  std::vector<std::string> received;

  loop.spawn([](queue<std::string>& target_q, std::vector<std::string>& out) -> task {
    while (auto item = co_await target_q.get()) {
      out.push_back(std::move(*item));
    }
    event_loop::current().stop();
  }(q, received));

  loop.spawn([](queue<std::string>& target_q) -> task {
    co_await sleep(10ms);
    co_await target_q.put("first");
    co_await sleep(10ms);
    co_await target_q.put("second");
    target_q.close();
  }(q));

  loop.run();

  const std::vector<std::string> expected{"first", "second"};
  EXPECT_EQ(received, expected);
}


TEST(queue_test, bounded_async_put_backpressure) {
  event_loop loop;
  queue<int> q(2);
  std::vector<int> trace;

  // Производитель пытается положить 4 элемента в очередь ёмкостью 2
  loop.spawn([](queue<int>& target_q, std::vector<int>& out_trace) -> task {
    co_await target_q.put(1);
    out_trace.push_back(1);
    co_await target_q.put(2);
    out_trace.push_back(2);

    // На 3-м элементе производитель должен приостановиться
    co_await target_q.put(3);
    out_trace.push_back(3);

    co_await target_q.put(4);
    out_trace.push_back(4);
    target_q.close();
  }(q, trace));

  // Потребитель ждёт 15ms, убеждается, что производитель положил только 2 элемента, и вычитывает их
  loop.spawn([](queue<int>& target_q, std::vector<int>& out_trace) -> task {
    co_await sleep(15ms);
    EXPECT_EQ(out_trace, (std::vector<int>{1, 2}));
    EXPECT_EQ(target_q.size(), 2u);

    std::vector<int> consumed;
    while (auto val = co_await target_q.get()) {
      consumed.push_back(*val);
    }

    EXPECT_EQ(consumed, (std::vector<int>{1, 2, 3, 4}));
    EXPECT_EQ(out_trace, (std::vector<int>{1, 2, 3, 4}));
    event_loop::current().stop();
  }(q, trace));

  loop.run();
}


TEST(queue_test, close_drains_remaining_items_and_unblocks_waiters) {
  event_loop loop;
  queue<int> q(1);

  bool blocked_put_threw = false;
  bool blocked_get_returned_nullopt = false;

  loop.spawn([](queue<int>& target_q, bool& put_threw_flag, bool& get_nullopt_flag) -> task {
    // Заполняем единственный слот буфера
    co_await target_q.put(100);

    // Запускаем производителя, который зависнет на переполненной очереди
    event_loop::current().spawn([](queue<int>& inner_q, bool& flag) -> task {
      try {
        co_await inner_q.put(200);
      } catch (const std::logic_error&) {
        flag = true;
      }
    }(target_q, put_threw_flag));

    co_await sleep(10ms);

    // Закрываем очередь: ожидающий put(200) должен проснуться с std::logic_error,
    // а элемент 100 должен остаться доступным для чтения
    target_q.close();
    EXPECT_TRUE(target_q.is_closed());
    EXPECT_FALSE(target_q.try_put(300));

    // Отдаём квант времени, чтобы пробуждённый put(200) успел поймать исключение
    co_await sleep(0ms);
    EXPECT_TRUE(put_threw_flag);

    // Повторный close() безопасен
    target_q.close();

    // Прямой вызов put() на закрытой очереди кидает std::logic_error
    EXPECT_THROW(co_await target_q.put(300), std::logic_error);

    // Дочитываем остаток из буфера
    auto item = co_await target_q.get();
    EXPECT_TRUE(item.has_value());
    if (item) {
      EXPECT_EQ(*item, 100);
    }

    // После опустошения буфера get() возвращает std::nullopt
    auto end_item = co_await target_q.get();
    EXPECT_FALSE(end_item.has_value());
    get_nullopt_flag = true;

    event_loop::current().stop();
  }(q, blocked_put_threw, blocked_get_returned_nullopt));

  loop.run();

  EXPECT_TRUE(blocked_put_threw);
  EXPECT_TRUE(blocked_get_returned_nullopt);
}


TEST(queue_test, mpmc_stress_in_multi_threaded_loop_runner) {
  constexpr int num_producers = 4;
  constexpr int num_consumers = 4;
  constexpr int items_per_producer = 250;
  constexpr int total_items = num_producers * items_per_producer;

  event_loop loop;
  queue<int> q(16);

  std::atomic<int> active_producers{num_producers};
  std::atomic<int> active_consumers{num_consumers};
  std::atomic<std::int64_t> produced_sum{0};
  std::atomic<std::int64_t> consumed_sum{0};
  std::atomic<int> consumed_count{0};

  for (int p = 0; p < num_producers; ++p) {
    loop.spawn([](
      queue<int>& target_q,
      int producer_id,
      int count,
      std::atomic<int>& active_prod,
      std::atomic<std::int64_t>& prod_sum
    ) -> task {
      for (int i = 1; i <= count; ++i) {
        const int value = producer_id * count + i;
        co_await target_q.put(value);
        prod_sum.fetch_add(value, std::memory_order_relaxed);
      }

      if (active_prod.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        target_q.close();
      }
    }(q, p, items_per_producer, active_producers, produced_sum));
  }

  for (int c = 0; c < num_consumers; ++c) {
    loop.spawn([](
      queue<int>& target_q,
      std::atomic<int>& active_cons,
      std::atomic<std::int64_t>& cons_sum,
      std::atomic<int>& cons_count
    ) -> task {
      while (auto value = co_await target_q.get()) {
        cons_sum.fetch_add(*value, std::memory_order_relaxed);
        cons_count.fetch_add(1, std::memory_order_relaxed);
      }

      if (active_cons.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        event_loop::current().stop();
      }
    }(q, active_consumers, consumed_sum, consumed_count));
  }

  loop_runner runner(loop, 4);
  runner.wait();

  EXPECT_EQ(consumed_count.load(), total_items);
  EXPECT_EQ(consumed_sum.load(), produced_sum.load());
  EXPECT_TRUE(q.empty());
  EXPECT_TRUE(q.is_closed());
}


TEST(queue_test, cancellation_of_blocked_get_and_put) {
  queue<int> q(1);
  event_loop loop;

  bool pre_stopped_get_threw = false;
  bool pre_stopped_put_threw = false;
  bool blocked_get_cancelled = false;
  bool second_consumer_got_item = false;
  bool blocked_put_cancelled = false;
  bool second_producer_succeeded = false;

  auto pre_stopped_coro = [&]() -> task {
    EXPECT_THROW(co_await q.get(), conserv::cancelled_error);
    pre_stopped_get_threw = true;

    EXPECT_THROW(co_await q.put(1), conserv::cancelled_error);
    pre_stopped_put_threw = true;
    EXPECT_TRUE(q.empty());
  };

  {
    std::stop_source pre_stopped;
    pre_stopped.request_stop();
    loop.spawn(conserv::with_stop_token(pre_stopped_coro(), pre_stopped.get_token()));
  }

  std::stop_source get_stop_src;
  std::stop_source put_stop_src;

  auto cancelled_consumer = [&]() -> task {
    try {
      co_await q.get();
    } catch (const conserv::cancelled_error&) {
      blocked_get_cancelled = true;
    }
  };

  auto valid_consumer = [&]() -> task {
    auto val = co_await q.get();
    if (val && *val == 42) {
      second_consumer_got_item = true;
    }
  };

  auto cancelled_producer = [&]() -> task {
    try {
      co_await q.put(999); // Не должен попасть в очередь после отмены
    } catch (const conserv::cancelled_error&) {
      blocked_put_cancelled = true;
    }
  };

  auto valid_producer = [&]() -> task {
    co_await q.put(777);
    second_producer_succeeded = true;
  };

  auto controller = [&]() -> task {
    co_await sleep(5ms);
    EXPECT_TRUE(pre_stopped_get_threw);
    EXPECT_TRUE(pre_stopped_put_threw);

    // 1. Тест отмены get(): ставим двух потребителей на пустую очередь
    loop.spawn(conserv::with_stop_token(cancelled_consumer(), get_stop_src.get_token()));
    loop.spawn(valid_consumer());

    co_await sleep(10ms);
    get_stop_src.request_stop();
    co_await sleep(10ms);
    EXPECT_TRUE(blocked_get_cancelled);
    EXPECT_FALSE(second_consumer_got_item);

    // Элемент 42 должен достаться второму потребителю
    co_await q.put(42);
    co_await sleep(10ms);
    EXPECT_TRUE(second_consumer_got_item);
    EXPECT_TRUE(q.empty());

    // 2. Тест отмены put(): заполняем очередь (ёмкость 1) и ставим двух производителей
    co_await q.put(100);
    loop.spawn(conserv::with_stop_token(cancelled_producer(), put_stop_src.get_token()));
    loop.spawn(valid_producer());

    co_await sleep(10ms);
    put_stop_src.request_stop();
    co_await sleep(10ms);
    EXPECT_TRUE(blocked_put_cancelled);
    EXPECT_FALSE(second_producer_succeeded);

    // Вычитываем 100 — освободившийся слот должен занять 777 (а не отменённый 999)
    auto first = co_await q.get();
    EXPECT_EQ(first, 100);
    co_await sleep(10ms);
    EXPECT_TRUE(second_producer_succeeded);

    auto second = co_await q.get();
    EXPECT_EQ(second, 777);
    EXPECT_TRUE(q.empty());

    event_loop::current().stop();
  };

  loop.spawn(controller());
  loop.run();

  EXPECT_TRUE(blocked_get_cancelled);
  EXPECT_TRUE(second_consumer_got_item);
  EXPECT_TRUE(blocked_put_cancelled);
  EXPECT_TRUE(second_producer_succeeded);
}


TEST(queue_test, try_put_and_try_get_wake_suspended_waiters) {
  queue<int> q(1);
  event_loop loop;

  std::optional<int> direct_received;
  bool producer_resumed = false;

  auto consumer = [&]() -> task {
    direct_received = co_await q.get();
  };

  auto producer = [&]() -> task {
    co_await q.put(20);
    producer_resumed = true;
  };

  auto controller = [&]() -> task {
    // Запускаем потребителя на пустой очереди
    loop.spawn(consumer());
    co_await sleep(10ms);

    // try_put должен напрямую передать 10 ожидающему потребителю
    EXPECT_TRUE(q.try_put(10));
    EXPECT_TRUE(q.empty());
    co_await sleep(10ms);
    EXPECT_EQ(direct_received, 10);

    // Заполняем единственный слот буфера и ставим производителя в ожидание
    EXPECT_TRUE(q.try_put(15));
    loop.spawn(producer());
    co_await sleep(10ms);
    EXPECT_FALSE(producer_resumed);

    // try_get должен забрать 15 и переложить 20 из ожидающего производителя в буфер
    EXPECT_EQ(q.try_get(), 15);
    EXPECT_EQ(q.size(), 1u);
    co_await sleep(10ms);
    EXPECT_TRUE(producer_resumed);
    EXPECT_EQ(q.try_get(), 20);

    event_loop::current().stop();
  };

  loop.spawn(controller());
  loop.run();
}

