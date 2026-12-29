export module conserv:generator;

import std;
import :error;
import :awaitable;


namespace conserv {


/// @brief Асинхронный корутинный генератор последовательности значений типа `T`.
///
/// Позволяет внутри одной корутины выполнять асинхронные операции (`co_await`)
/// и по мере готовности отдавать значения потребителю через `co_yield`.
///
/// Возвращаемый тип `next()` автоматически адаптируется под `T`:
/// - для типов-значений `generator<U>` возвращает `awaitable<std::optional<U>>`
///   (`std::nullopt` сигнализирует об окончании потока);
/// - для типов-указателей `generator<U*>` возвращает плоский `awaitable<U*>`
///   (`nullptr` сигнализирует об окончании потока, исключая двойную обёртку `std::optional<U*>`).
///
/// Использует симметричную передачу управления (`symmetric transfer`) без роста стека
/// и автоматически пробрасывает `std::stop_token` потребителя внутрь генератора.
///
/// @tparam T Тип генерируемых элементов (перемещаемый тип-значение или указатель `U*`).
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///
/// @code
/// // 1. Генератор значений:
/// conserv::generator<int> numbers() {
///   co_yield 1;
///   co_yield 2;
/// }
/// auto numbers_gen = numbers();
/// while (auto item = co_await numbers_gen.next()) {
///   std::println("{}", *item);
/// }
///
/// // 2. Генератор указателей:
/// conserv::generator<const node*> nodes(const std::vector<node>& items) {
///   for (const auto& n : items) {
///     co_yield &n;
///   }
/// }
/// auto nodes_gen = nodes(list);
/// while (const auto* ptr = co_await nodes_gen.next()) {
///   std::println("{}", ptr->id);
/// }
/// @endcode
export
template <typename T>
class [[nodiscard]] generator {
public:
  /// @brief Признак того, что параметром шаблона `T` является тип-указатель.
  static constexpr bool is_pointer = std::is_pointer_v<T>;

  /// @brief Тип элемента, передаваемого в `co_yield`.
  using value_type = std::conditional_t<is_pointer, T, std::remove_cvref_t<T>>;

  /// @brief Тип значения, возвращаемого из `co_await next()` (`T` для указателей или `std::optional<value_type>` для значений).
  using result_type = std::conditional_t<is_pointer, T, std::optional<value_type>>;

  struct promise_type : detail::stop_token_provider {
    std::conditional_t<is_pointer, T, std::optional<value_type>> current_value{};
    std::exception_ptr                                           exception;
    std::coroutine_handle<>                                      consumer;

    generator get_return_object() noexcept {
      return generator(std::coroutine_handle<promise_type>::from_promise(*this));
    }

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
    final_awaiter yield_value(U&& value)
      noexcept(!is_pointer && std::is_nothrow_constructible_v<value_type, U&&>) {
      if constexpr (is_pointer) {
        T ptr = std::forward<U>(value);
        if (ptr == nullptr) {
          throw invalid_argument("generator<T*> cannot yield nullptr (reserved as end-of-stream sentinel)");
        }
        current_value = ptr;
      } else {
        current_value.emplace(std::forward<U>(value));
      }
      return {};
    }

    void return_void() const noexcept {}

    void unhandled_exception() noexcept {
      exception = std::current_exception();
    }
  };

  using handle_type = std::coroutine_handle<promise_type>;

public:
  /// @brief Создаёт пустой (завершённый) генератор.
  generator() noexcept = default;

  /// @brief Конструирует генератор из дескриптора корутины.
  explicit generator(handle_type handle) noexcept
    : handle_(handle) {
  }

  generator(const generator&) = delete;
  generator& operator=(const generator&) = delete;

  /// @brief Конструктор перемещения.
  generator(generator&& rhs) noexcept
    : handle_(std::exchange(rhs.handle_, nullptr)) {
  }

  /// @brief Оператор перемещающего присваивания (уничтожает предыдущий фрейм корутины при наличии).
  generator& operator=(generator&& rhs) noexcept {
    if (this != &rhs) {
      if (handle_) {
        handle_.destroy();
      }
      handle_ = std::exchange(rhs.handle_, nullptr);
    }
    return *this;
  }

  /// @brief Уничтожает фрейм корутины генератора, если он ещё не был завершён.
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
  ///
  /// Возобновляет корутину генератора до следующего `co_yield` или `co_return`.
  /// Пробрасывает активный `std::stop_token` потребителя внутрь генератора.
  ///
  /// @return Очередной элемент:
  ///         - для `generator<U>` — `std::optional<U>` (или `std::nullopt` при завершении);
  ///         - для `generator<U*>` — указатель `U*` (или `nullptr` при завершении).
  /// @throws conserv::cancelled_error Если запрошена остановка через `std::stop_token`.
  /// @throws conserv::invalid_argument Если `generator<U*>` попытался отдать `nullptr` через `co_yield`.
  /// @throws Любое другое исключение, выброшенное внутри тела генератора.
  awaitable<result_type> next() {
    if (!handle_ || handle_.done()) {
      co_return result_type{};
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
        if constexpr (is_pointer) {
          p.current_value = nullptr;
        } else {
          p.current_value.reset();
        }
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
      co_return result_type{};
    }

    if constexpr (is_pointer) {
      co_return std::exchange(p.current_value, nullptr);
    } else {
      std::optional<value_type> result = std::move(p.current_value);
      p.current_value.reset();
      co_return result;
    }
  }

private:
  handle_type handle_ = nullptr;
};


} // namespace conserv
