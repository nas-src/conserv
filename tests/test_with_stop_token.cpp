#include <gtest/gtest.h>

import std;
import conserv;

using namespace conserv;


namespace {


template <typename T>
T run_sync(awaitable<T> coro) {
  event_loop loop;
  using storage_t = std::conditional_t<
    std::is_void_v<T>,
    std::monostate,
    std::conditional_t<std::is_reference_v<T>, std::remove_reference_t<T>*, T>
  >;
  std::optional<storage_t> result;
  std::exception_ptr ex;

  auto wrapper = [&]() -> task {
    try {
      if constexpr (std::is_void_v<T>) {
        co_await std::move(coro);
      } else if constexpr (std::is_reference_v<T>) {
        result.emplace(std::addressof(co_await std::move(coro)));
      } else {
        result.emplace(co_await std::move(coro));
      }
    } catch (...) {
      ex = std::current_exception();
    }
    loop.stop();
  };

  loop.spawn(wrapper());
  loop.run();

  if (ex) {
    std::rethrow_exception(ex);
  }
  if constexpr (std::is_reference_v<T>) {
    return **result;
  } else if constexpr (!std::is_void_v<T>) {
    return std::move(*result);
  }
}


awaitable<bool> check_nested_token_cancelled(int depth) {
  if (depth > 0) {
    co_return co_await check_nested_token_cancelled(depth - 1);
  }
  auto token = co_await current_stop_token();
  co_return token.stop_requested();
}


} // namespace


TEST(with_stop_token_test, default_coroutine_has_no_stop_token) {
  const bool stop_possible = run_sync([]() -> awaitable<bool> {
    auto token = co_await current_stop_token();
    co_return token.stop_possible();
  }());

  EXPECT_FALSE(stop_possible);
}


TEST(with_stop_token_test, propagates_stop_token_through_nested_coroutines) {
  std::stop_source src;

  const bool before_stop = run_sync(
    with_stop_token(check_nested_token_cancelled(3), src.get_token())
  );
  EXPECT_FALSE(before_stop);

  src.request_stop();

  const bool after_stop = run_sync(
    with_stop_token(check_nested_token_cancelled(3), src.get_token())
  );
  EXPECT_TRUE(after_stop);
}


TEST(with_stop_token_test, combines_parent_and_local_tokens_when_local_stops) {
  std::stop_source parent_src;
  std::stop_source local_src;

  auto parent_coro = [&]() -> awaitable<std::pair<bool, bool>> {
    auto child = [&]() -> awaitable<bool> {
      local_src.request_stop();
      auto token = co_await current_stop_token();
      co_return token.stop_requested();
    };

    const bool child_cancelled = co_await with_stop_token(child(), local_src.get_token());
    auto parent_token = co_await current_stop_token();
    co_return std::pair{child_cancelled, parent_token.stop_requested()};
  };

  const auto [child_cancelled, parent_cancelled] = run_sync(
    with_stop_token(parent_coro(), parent_src.get_token())
  );

  // Дочерняя операция отменена, а родительская продолжает работу в штатном режиме
  EXPECT_TRUE(child_cancelled);
  EXPECT_FALSE(parent_cancelled);
}


TEST(with_stop_token_test, combines_parent_and_local_tokens_when_parent_stops) {
  std::stop_source parent_src;
  std::stop_source local_src;

  auto parent_coro = [&]() -> awaitable<bool> {
    auto child = [&]() -> awaitable<bool> {
      parent_src.request_stop();
      auto token = co_await current_stop_token();
      co_return token.stop_requested();
    };

    co_return co_await with_stop_token(child(), local_src.get_token());
  };

  const bool child_cancelled = run_sync(
    with_stop_token(parent_coro(), parent_src.get_token())
  );

  // Остановка родителя должна автоматически отменить вложенный with_stop_token
  EXPECT_TRUE(child_cancelled);
}


TEST(with_stop_token_test, works_with_empty_local_token_and_preserves_parent) {
  std::stop_source parent_src;
  parent_src.request_stop();

  auto parent_coro = [&]() -> awaitable<bool> {
    auto child = [&]() -> awaitable<bool> {
      auto token = co_await current_stop_token();
      co_return token.stop_requested();
    };

    // Передаём пустой std::stop_token{} — должен сохраниться родительский токен
    co_return co_await with_stop_token(child(), std::stop_token{});
  };

  const bool is_stopped = run_sync(
    with_stop_token(parent_coro(), parent_src.get_token())
  );
  EXPECT_TRUE(is_stopped);
}


TEST(with_stop_token_test, forwards_values_references_and_exceptions) {
  std::stop_source src;

  // 1. Возврат значения
  const int val = run_sync(
    with_stop_token([]() -> awaitable<int> { co_return 42; }(), src.get_token())
  );
  EXPECT_EQ(val, 42);

  // 2. Возврат ссылки (awaitable<T&>)
  int target = 100;
  int& ref = run_sync(
    with_stop_token([&]() -> awaitable<int&> { co_return target; }(), src.get_token())
  );
  EXPECT_EQ(&ref, &target);

  // 3. Проброс исключения cancelled_error
  src.request_stop();
  EXPECT_THROW(
    run_sync(
      with_stop_token([]() -> awaitable<void> {
        auto token = co_await current_stop_token();
        if (token.stop_requested()) {
          throw cancelled_error();
        }
      }(), src.get_token())
    ),
    cancelled_error
  );
}
