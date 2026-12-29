export module conserv:awaitable;

import std;


namespace conserv {


export template <typename T = void>
class awaitable;


namespace detail {


struct stop_token_provider {
  std::stop_token stop_token{};
};


struct current_stop_token_awaiter {
  std::stop_token token{};

  bool await_ready() const noexcept { return false; }

  template <typename Promise>
  bool await_suspend(std::coroutine_handle<Promise> caller) noexcept {
    if constexpr (std::derived_from<Promise, stop_token_provider>) {
      token = caller.promise().stop_token;
    }
    return false;
  }

  std::stop_token await_resume() const noexcept {
    return token;
  }
};


struct final_awaiter {
  bool await_ready() const noexcept {
    return false;
  }

  template <typename Promise>
  std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> coroutine) noexcept {
    if (auto continuation = coroutine.promise().continuation) {
      return continuation;
    }
    return std::noop_coroutine();
  }

  void await_resume() const noexcept {}
};


template <typename T>
struct base_awaitable_promise : stop_token_provider {
  std::coroutine_handle<> continuation{nullptr};

  awaitable<T> get_return_object() noexcept {
    return awaitable<T>{std::coroutine_handle<typename awaitable<T>::promise_type>::from_promise(
      static_cast<typename awaitable<T>::promise_type&>(*this)
    )};
  }

  std::suspend_always initial_suspend() const noexcept {
    return {};
  }

  final_awaiter final_suspend() const noexcept {
    return {};
  }
};


template <typename T>
struct awaitable_promise : base_awaitable_promise<T> {
  using result_variant = std::variant<
    std::monostate,
    T,
    std::exception_ptr
  >;

  result_variant result;

  template <typename U>
  requires std::constructible_from<T, U&&>
  void return_value(U&& value) noexcept(std::is_nothrow_constructible_v<T, U&&>) {
    result.template emplace<1>(std::forward<U>(value));
  }

  void unhandled_exception() noexcept {
    result.template emplace<2>(std::current_exception());
  }

  T& get_result() & {
    if (auto* ex = std::get_if<2>(&result)) {
      std::rethrow_exception(*ex);
    }
    return std::get<1>(result);
  }

  T&& get_result() && {
    if (auto* ex = std::get_if<2>(&result)) {
      std::rethrow_exception(*ex);
    }
    return std::get<1>(std::move(result));
  }
};


template <typename T>
struct awaitable_promise<T&> : base_awaitable_promise<T&> {
  using result_variant = std::variant<
    std::monostate,
    T*,
    std::exception_ptr
  >;

  result_variant result;

  void return_value(T& value) noexcept {
    result.template emplace<1>(std::addressof(value));
  }

  void unhandled_exception() noexcept {
    result.template emplace<2>(std::current_exception());
  }

  T& get_result() const {
    if (auto* ex = std::get_if<2>(&result)) {
      std::rethrow_exception(*ex);
    }
    return *std::get<1>(result);
  }
};


template <>
struct awaitable_promise<void> : base_awaitable_promise<void> {
  std::exception_ptr exception{nullptr};

  void return_void() noexcept {}

  void unhandled_exception() noexcept {
    exception = std::current_exception();
  }

  void get_result() const {
    if (exception) {
      std::rethrow_exception(exception);
    }
  }
};


} // namespace detail


/// @brief Возвращает `std::stop_token`, привязанный к текущей выполняемой корутине.
///
/// Позволяет проверять запрос на отмену (`token.stop_requested()`) внутри длительных
/// циклов без операций приостановки или передавать токен во внешние синхронные API.
///
/// @code
/// conserv::awaitable<void> compute_loop() {
///   auto token = co_await conserv::current_stop_token();
///   for (int i = 0; i < 1'000'000; ++i) {
///     if (token.stop_requested()) {
///       throw conserv::cancelled_error();
///     }
///   }
/// }
/// @endcode
export
inline auto current_stop_token() noexcept {
  return detail::current_stop_token_awaiter{};
}


/// @brief Асинхронная операция (корутина), возвращающая результат типа `T`.
///
/// Лениво запускается при вызове `co_await`, приостанавливает вызывающую корутину
/// до завершения работы и возобновляет её через симметричную передачу управления (`symmetric transfer`).
/// Автоматически наследует `std::stop_token` от вызывающей корутины для кооперативной отмены.
///
/// @tparam T Тип возвращаемого значения (по умолчанию `void`).
///
/// @note Тип является некопируемым (`move-only`). При разрушении невыполненного или завершённого
///       объекта фрейм корутины автоматически уничтожается в деструкторе `~awaitable()`.
///
/// @code
/// conserv::awaitable<int> compute(int x) {
///   co_await conserv::sleep(10ms);
///   co_return x * 2;
/// }
///
/// conserv::task run() {
///   int value = co_await compute(21); // 42
/// }
/// @endcode
export
template <typename T>
class [[nodiscard]] awaitable {
public:
  /// @brief Тип промиса, управляющего состоянием и результатом корутины.
  using promise_type = detail::awaitable_promise<T>;

  /// @brief Дескриптор фрейма корутины.
  using coroutine_handle = std::coroutine_handle<promise_type>;

private:
  template <bool IsRvalue>
  struct awaiter {
    coroutine_handle coroutine;

    bool await_ready() const noexcept {
      return !coroutine || coroutine.done();
    }

    template <typename Promise>
    std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> caller) noexcept {
      coroutine.promise().continuation = caller;
      if (!coroutine.promise().stop_token.stop_possible()) {
        if constexpr (std::derived_from<Promise, detail::stop_token_provider>) {
          coroutine.promise().stop_token = caller.promise().stop_token;
        }
      }
      return coroutine;
    }

    decltype(auto) await_resume() {
      if constexpr (std::is_void_v<T>) {
        coroutine.promise().get_result();
      } else if constexpr (IsRvalue) {
        return std::move(coroutine.promise()).get_result();
      } else {
        return coroutine.promise().get_result();
      }
    }
  };

public:
  /// @brief Создаёт пустой объект `awaitable`, не связанный с корутиной.
  awaitable() noexcept = default;

  /// @brief Создаёт объект `awaitable` из дескриптора корутины.
  /// @param coroutine Дескриптор приостановленной корутины.
  explicit awaitable(coroutine_handle coroutine) noexcept
    : coroutine_(coroutine) {
  }

  /// @brief Конструктор перемещения. Передаёт владение фреймом корутины от `rhs`.
  /// @param rhs Исходный объект (после перемещения становится пустым).
  awaitable(awaitable&& rhs) noexcept
    : coroutine_(std::exchange(rhs.coroutine_, {})) {
  }

  /// @brief Уничтожает фрейм корутины и освобождает связанные с ним ресурсы.
  ~awaitable() {
    if (coroutine_) {
      coroutine_.destroy();
    }
  }

  awaitable(const awaitable&) = delete;
  awaitable& operator=(const awaitable&) = delete;

  /// @brief Оператор перемещающего присваивания.
  /// @param rhs Исходный объект.
  /// @return Ссылка на `*this`.
  awaitable& operator=(awaitable&& rhs) noexcept {
    if (this != &rhs) {
      if (coroutine_) {
        coroutine_.destroy();
      }
      coroutine_ = std::exchange(rhs.coroutine_, {});
    }
    return *this;
  }

  /// @brief Ожидание завершения корутины по lvalue-ссылке (`co_await obj`).
  /// @return Объект ожидания, возвращающий `T&` (или `void` для `awaitable<void>`).
  /// @throws Любое неперехваченное исключение, возникшее внутри корутины.
  auto operator co_await() & noexcept {
    return awaiter<false>{coroutine_};
  }

  /// @brief Ожидание завершения корутины с перемещением результата (`co_await std::move(obj)` или `co_await fn()`).
  /// @return Объект ожидания, возвращающий `T&&` (или `void` для `awaitable<void>`).
  /// @throws Любое неперехваченное исключение, возникшее внутри корутины.
  auto operator co_await() && noexcept {
    return awaiter<true>{coroutine_};
  }

  /// @brief Проверяет, завершено ли выполнение корутины.
  /// @return `true`, если корутина уже завершилась или объект пуст; иначе `false`.
  bool is_ready() const noexcept {
    return !coroutine_ || coroutine_.done();
  }

private:
  void set_stop_token(std::stop_token token) noexcept {
    if (coroutine_) {
      coroutine_.promise().stop_token = std::move(token);
    }
  }

private:
  template <typename U>
  friend awaitable<U> with_stop_token(awaitable<U>, std::stop_token);

  coroutine_handle coroutine_{};
};


} // namespace conserv