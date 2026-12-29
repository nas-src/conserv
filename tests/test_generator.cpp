#include <gtest/gtest.h>

import std;
import conserv;

using conserv::awaitable;
using conserv::cancelled_error;
using conserv::event_loop;
using conserv::generator;
using conserv::sleep;
using conserv::with_stop_token;


namespace {


template <typename T>
T run_sync(awaitable<T> coro) {
  event_loop loop;
  std::optional<T> result;
  std::exception_ptr err;

  auto tsk = [&]() -> conserv::task {
    try {
      result.emplace(co_await std::move(coro));
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };
  loop.spawn(tsk());
  loop.run();
  if (err) {
    std::rethrow_exception(err);
  }
  return std::move(*result);
}

void run_sync(awaitable<void> coro) {
  event_loop loop;
  std::exception_ptr err;

  auto tsk = [&]() -> conserv::task {
    try {
      co_await std::move(coro);
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };
  loop.spawn(tsk());
  loop.run();
  if (err) {
    std::rethrow_exception(err);
  }
}


} // namespace


TEST(generator_test, default_constructed_is_empty_and_returns_nullopt) {
  run_sync([]() -> awaitable<void> {
    generator<int> gen;
    EXPECT_FALSE(static_cast<bool>(gen));

    auto first = co_await gen.next();
    EXPECT_FALSE(first.has_value());
  }());
}


TEST(generator_test, lazy_start_and_sequential_yield_with_sleep) {
  bool started = false;

  auto make_gen = [&]() -> generator<int> {
    started = true;
    for (int i = 1; i <= 3; ++i) {
      co_await sleep(std::chrono::milliseconds{5});
      co_yield i * 10;
    }
  };

  run_sync([&]() -> awaitable<void> {
    auto gen = make_gen();
    EXPECT_TRUE(static_cast<bool>(gen));
    // Генератор ленивый — тело ещё не запускалось до первого next()
    EXPECT_FALSE(started);

    std::vector<int> values;
    while (auto val = co_await gen.next()) {
      EXPECT_TRUE(started);
      values.push_back(*val);
    }

    EXPECT_EQ(values, (std::vector<int>{10, 20, 30}));

    // Повторные вызовы next() после завершения безопасно возвращают nullopt
    EXPECT_FALSE((co_await gen.next()).has_value());
    EXPECT_FALSE(static_cast<bool>(gen));
  }());
}


TEST(generator_test, supports_move_only_types) {
  auto make_ptrs = []() -> generator<std::unique_ptr<int>> {
    co_yield std::make_unique<int>(100);
    co_await sleep(std::chrono::milliseconds{2});
    co_yield std::make_unique<int>(200);
  };

  run_sync([&]() -> awaitable<void> {
    auto gen = make_ptrs();

    auto p1 = co_await gen.next();
    EXPECT_TRUE(p1.has_value());
    if (p1.has_value()) {
      EXPECT_EQ(**p1, 100);
    }

    auto p2 = co_await gen.next();
    EXPECT_TRUE(p2.has_value());
    if (p2.has_value()) {
      EXPECT_EQ(**p2, 200);
    }

    auto p3 = co_await gen.next();
    EXPECT_FALSE(p3.has_value());
  }());
}


TEST(generator_test, propagates_exception_and_cleans_up_frame) {
  auto faulty_gen = []() -> generator<std::string> {
    co_yield "first";
    co_await sleep(std::chrono::milliseconds{2});
    throw conserv::runtime_error("generator failed");
  };

  run_sync([&]() -> awaitable<void> {
    auto gen = faulty_gen();

    auto first = co_await gen.next();
    EXPECT_TRUE(first.has_value());
    if (first.has_value()) {
      EXPECT_EQ(*first, "first");
    }

    EXPECT_THROW(co_await gen.next(), conserv::runtime_error);
    EXPECT_FALSE((co_await gen.next()).has_value());
  }());
}


TEST(generator_test, propagates_stop_token_cancellation) {
  auto infinite_gen = []() -> generator<int> {
    int i = 0;
    while (true) {
      co_await sleep(std::chrono::milliseconds{50});
      co_yield ++i;
    }
  };

  run_sync([&]() -> awaitable<void> {
    std::stop_source stop_src;

    auto consumer = [&]() -> awaitable<int> {
      auto gen = infinite_gen();
      int count = 0;
      while (auto item = co_await gen.next()) {
        ++count;
        if (count == 2) {
          stop_src.request_stop();
        }
      }
      co_return count;
    };

    EXPECT_THROW(
      co_await with_stop_token(consumer(), stop_src.get_token()),
      cancelled_error
    );
  }());
}


TEST(generator_test, symmetric_transfer_handles_deep_synchronous_yields_without_stack_overflow) {
  constexpr int total_items = 100'000;

  auto fast_gen = []() -> generator<int> {
    for (int i = 0; i < total_items; ++i) {
      co_yield i;
    }
  };

  const std::int64_t sum = run_sync([&]() -> awaitable<std::int64_t> {
    auto gen = fast_gen();
    std::int64_t acc = 0;
    while (auto item = co_await gen.next()) {
      acc += *item;
    }
    co_return acc;
  }());

  const std::int64_t expected = static_cast<std::int64_t>(total_items - 1) * total_items / 2;
  EXPECT_EQ(sum, expected);
}
