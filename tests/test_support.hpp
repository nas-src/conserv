#pragma once

// Синхронный запуск awaitable в отдельном event_loop.
// Подключается после `import std;` и `import conserv;` в .cpp-файле теста.
template <typename T>
T run_sync(conserv::awaitable<T> coro) {
  conserv::event_loop loop;
  using inner_t = std::remove_reference_t<T>;
  using storage_t = std::conditional_t<
    std::is_void_v<T>,
    std::monostate,
    std::conditional_t<std::is_reference_v<T>, std::reference_wrapper<inner_t>, T>
  >;
  std::optional<storage_t> result;
  std::exception_ptr ex;

  auto wrapper = [&]() -> conserv::task {
    try {
      if constexpr (std::is_void_v<T>) {
        co_await std::move(coro);
      } else if constexpr (std::is_reference_v<T>) {
        result.emplace(std::ref(co_await std::move(coro)));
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
    return result->get();
  } else if constexpr (!std::is_void_v<T>) {
    return std::move(*result);
  }
}
