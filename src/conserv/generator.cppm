export module conserv:generator;

import std;
import :error;
import :awaitable;


namespace conserv {


/// @brief Асинхронный корутинный генератор последовательности значений типа `T`.
///
/// Позволяет внутри одной корутины выполнять асинхронные операции (`co_await`)
/// и по мере готовности отдавать значения потребителю через `co_yield`.
/// Потребитель получает элементы с помощью `while (auto item = co_await gen.next())`.
///
/// Использует симметричную передачу управления (`symmetric transfer`) без роста стека
/// и автоматически пробрасывает `std::stop_token` потребителя внутрь генератора.
///
/// @tparam T Тип генерируемых значений (должен быть перемещаемым).
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
export
template <typename T>
class [[nodiscard]] generator {
public:
  using value_type = std::remove_cvref_t<T>;

  struct promise_type : detail::stop_token_provider {
    std::optional<value_type> current_value;
    std::exception_ptr        exception;
    std::coroutine_handle<>   consumer;

    generator get_return_object() noexcept {
      return generator(std::coroutine_handle<promise_type>::from_promise(*this));
    }

    // Ленивый старт: генератор начинает выполнение только при первом вызове next()
    std::suspend_always initial_suspend() const noexcept {
      return {};
    }

    struct final_awaiter {
      bool await_ready() const noexcept {
        return false;
      }

      std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> h) noexcept {
        auto& p = h.promise();
        return p.consumer ? p.consumer : std::noop_coroutine();
      }

      void await_resume() const noexcept {}
    };

    final_awaiter final_suspend() const noexcept {
      return {};
    }

    template <typename U>
    requires std::constructible_from<value_type, U&&>
    final_awaiter yield_value(U&& value) noexcept(std::is_nothrow_constructible_v<value_type, U&&>) {
      current_value.emplace(std::forward<U>(value));
      return {};
    }

    void return_void() const noexcept {}

    void unhandled_exception() noexcept {
      exception = std::current_exception();
    }
  };

  using handle_type = std::coroutine_handle<promise_type>;

public:
  generator() noexcept = default;

  explicit generator(handle_type handle) noexcept
    : handle_(handle) {
  }

  generator(const generator&) = delete;
  generator& operator=(const generator&) = delete;

  generator(generator&& rhs) noexcept
    : handle_(std::exchange(rhs.handle_, nullptr)) {
  }

  generator& operator=(generator&& rhs) noexcept {
    if (this != &rhs) {
      if (handle_) {
        handle_.destroy();
      }
      handle_ = std::exchange(rhs.handle_, nullptr);
    }
    return *this;
  }

  ~generator() {
    if (handle_) {
      handle_.destroy();
    }
  }

  /// @brief Проверяет, содержит ли объект активную корутину генератора.
  explicit operator bool() const noexcept {
    return handle_ != nullptr;
  }

  /// @brief Асинхронно запрашивает следующее значение из генератора.
  /// @return Очередной элемент `T` либо `std::nullopt`, если генератор завершился (`co_return`).
  /// @throws Любое исключение, выброшенное внутри тела генератора (включая `conserv::cancelled_error`).
  awaitable<std::optional<value_type>> next() {
    if (!handle_ || handle_.done()) {
      co_return std::nullopt;
    }

    auto token = co_await current_stop_token();
    if (token.stop_requested()) {
      throw cancelled_error();
    }

    struct step_awaiter {
      handle_type     gen_handle;
      std::stop_token caller_token;

      bool await_ready() const noexcept {
        return !gen_handle || gen_handle.done();
      }

      std::coroutine_handle<> await_suspend(std::coroutine_handle<> caller) noexcept {
        auto& p = gen_handle.promise();
        p.consumer = caller;
        p.stop_token = std::move(caller_token);
        p.current_value.reset();
        return gen_handle;
      }

      void await_resume() const noexcept {}
    };

    co_await step_awaiter{handle_, std::move(token)};

    auto& p = handle_.promise();
    if (p.exception) {
      auto ex = std::exchange(p.exception, nullptr);
      handle_.destroy();
      handle_ = nullptr;
      std::rethrow_exception(ex);
    }

    if (handle_.done()) {
      handle_.destroy();
      handle_ = nullptr;
      co_return std::nullopt;
    }

    std::optional<value_type> result = std::move(p.current_value);
    p.current_value.reset();
    co_return result;
  }

private:
  handle_type handle_ = nullptr;
};


} // namespace conserv
