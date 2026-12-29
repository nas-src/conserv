export module conserv.http.server:from_request;

import std;
import conserv;
import conserv.http;
import conserv.schema;
import :path_params;
import :request_context;


namespace conserv::http::server {
namespace detail {


template <typename T>
concept extractable_scalar =
  std::same_as<T, std::string_view> ||
  std::same_as<T, std::string> ||
  std::same_as<T, bool> ||
  (std::integral<T> && !std::same_as<T, bool>) ||
  std::floating_point<T> ||
  std::same_as<T, uuid> ||
  schema::has_enum_mapping<T>;


template <extractable_scalar T>
std::optional<T> parse_scalar(std::string_view raw) {
  if constexpr (std::same_as<T, std::string_view>) {
    return raw;
  } else if constexpr (std::same_as<T, std::string>) {
    return std::string(raw);
  } else if constexpr (std::same_as<T, bool>) {
    if (raw == "true" || raw == "1" || raw == "yes" || raw == "on") {
      return true;
    }
    if (raw == "false" || raw == "0" || raw == "no" || raw == "off") {
      return false;
    }
    return std::nullopt;
  } else if constexpr ((std::integral<T> && !std::same_as<T, bool>) || std::floating_point<T>) {
    if (raw.empty()) {
      return std::nullopt;
    }
    T val{};
    const auto* end = raw.data() + raw.size();
    auto [ptr, ec] = std::from_chars(raw.data(), end, val);
    if (ec == std::errc{} && ptr == end) {
      return val;
    }
    return std::nullopt;
  } else if constexpr (std::same_as<T, uuid>) {
    return uuid::parse(raw);
  } else if constexpr (schema::has_enum_mapping<T>) {
    static_assert(schema::has_enum_mapping<T>, "unsupported scalar type in parse_scalar");
    for (const auto& [enum_val, name] : schema::enum_mapping<T>::entries) {
      if (name == raw) {
        return enum_val;
      }
    }
    return std::nullopt;
  }
}


} // namespace detail


/// @brief Базовый класс-маркер для пользовательских и встроенных HTTP-экстракторов.
///
/// Унаследуйте свой класс от `from_request` и определите статический метод
/// `extract(request_context&)` (синхронный или возвращающий `conserv::awaitable<T>`),
/// чтобы использовать его напрямую в аргументах обработчиков маршрутов `router`.
///
/// @code
/// struct bearer_token : conserv::http::server::from_request {
///   std::string_view token;
///
///   static bearer_token extract(const conserv::http::server::request_context& ctx) {
///     auto auth = ctx.request_headers().value(conserv::http::known_header::authorization);
///     if (!auth || !auth->starts_with("Bearer ")) {
///       throw conserv::http::bad_request_error("missing or invalid Bearer token");
///     }
///     return bearer_token{auth->substr(7)};
///   }
/// };
/// @endcode
export
struct from_request {};


/// @brief Концепт, проверяющий, является ли тип `T` HTTP-экстрактором (`path_param`, `query_param` и др.).
///
/// Используется роутером при инстанцировании обработчиков для автоматического извлечения
/// типизированных параметров из `request_context` (в отличие от сервисов, разрешаемых через `conserv.ioc`).
export
template <typename T>
concept extractor = std::derived_from<
  std::remove_cvref_t<T>,
  from_request
>;


/// @brief Типизированный экстрактор обязательного параметра пути.
///
/// Извлекает параметр с именем `Name` из `ctx.params()` и преобразует его в тип `T`.
/// При отсутствии параметра в маршруте или ошибке преобразования формата выбрасывает
/// `bad_request_error` (HTTP 400).
///
/// @tparam T Целевой тип (`std::string_view`, `std::string`, `bool`, целочисленный или вещественный тип).
/// @tparam Name Имя параметра пути из шаблона маршрута (например, `"id"` для `"/users/{id}"`).
///
/// @code
/// awaitable<void> get_user(request_context& ctx, path_param<std::uint64_t, "id"> id) {
///   co_await ctx.reply(http::status::ok, std::format("User #{}", *id));
/// }
/// @endcode
export
template <detail::extractable_scalar T, fixed_string Name>
class path_param : public from_request {
public:
  using value_type = T;

  /// @brief Имя параметра пути, заданное в шаблонном аргументе.
  static constexpr std::string_view param_name = Name.view();

  /// @brief Извлекает и разбирает параметр пути из контекста HTTP-запроса.
  /// @param ctx Контекст текущего запроса.
  /// @return Экземпляр `path_param` с распарсенным значением.
  /// @throws bad_request_error Если параметр отсутствует или имеет некорректный формат.
  static path_param extract(const request_context& ctx) {
    const auto raw = ctx.params().get(param_name);
    if (!raw.has_value()) {
      throw bad_request_error(std::format("missing required path parameter '{}'", param_name));
    }

    auto parsed = detail::parse_scalar<T>(*raw);
    if (!parsed.has_value()) {
      throw bad_request_error(std::format("invalid format for path parameter '{}'", param_name));
    }

    return path_param(std::move(*parsed));
  }

  /// @brief Возвращает константную ссылку на извлечённое значение.
  const T& value() const noexcept {
    return value_;
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const T& operator*() const noexcept {
    return value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const T* operator->() const noexcept {
    return std::addressof(value_);
  }

  /// @brief Неявное преобразование к константной ссылке на значение типа `T`.
  operator const T&() const noexcept {
    return value_;
  }

private:
  explicit path_param(T val) noexcept(std::is_nothrow_move_constructible_v<T>)
    : value_(std::move(val)) {
  }

private:
  T value_;
};


/// @brief Типизированный экстрактор обязательного query-параметра.
///
/// Извлекает параметр с именем `Name` из `ctx.query()` и преобразует его в тип `T`.
/// При отсутствии параметра в строке запроса или ошибке преобразования формата
/// выбрасывает `bad_request_error` (HTTP 400).
///
/// @tparam T Целевой тип (`std::string_view`, `std::string`, `bool`, целочисленный или вещественный тип).
/// @tparam Name Имя query-параметра (например, `"page"` для `"?page=2"`).
export
template <detail::extractable_scalar T, fixed_string Name>
class query_param : public from_request {
public:
  using value_type = T;

  /// @brief Имя query-параметра, заданное в шаблонном аргументе.
  static constexpr std::string_view param_name = Name.view();

  /// @brief Извлекает и разбирает query-параметр из контекста HTTP-запроса.
  /// @param ctx Контекст текущего запроса.
  /// @return Экземпляр `query_param` с распарсенным значением.
  /// @throws bad_request_error Если параметр отсутствует или имеет некорректный формат.
  static query_param extract(const request_context& ctx) {
    const auto raw = ctx.query().value(param_name);
    if (!raw.has_value()) {
      throw bad_request_error(std::format("missing required query parameter '{}'", param_name));
    }

    auto parsed = detail::parse_scalar<T>(*raw);
    if (!parsed.has_value()) {
      throw bad_request_error(std::format("invalid format for query parameter '{}'", param_name));
    }

    return query_param(std::move(*parsed));
  }

  /// @brief Возвращает константную ссылку на извлечённое значение.
  const T& value() const noexcept {
    return value_;
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const T& operator*() const noexcept {
    return value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const T* operator->() const noexcept {
    return std::addressof(value_);
  }

  /// @brief Неявное преобразование к константной ссылке на значение типа `T`.
  operator const T&() const noexcept {
    return value_;
  }

private:
  explicit query_param(T val) noexcept(std::is_nothrow_move_constructible_v<T>)
    : value_(std::move(val)) {
  }

private:
  T value_;
};


/// @brief Типизированный экстрактор необязательного query-параметра.
///
/// Если параметр `Name` отсутствует в строке запроса, содержит `std::nullopt`.
/// Если параметр передан, но его значение невозможно преобразовать в тип `T`,
/// выбрасывает `bad_request_error` (HTTP 400).
///
/// @tparam T Целевой тип (`std::string_view`, `std::string`, `bool`, целочисленный или вещественный тип).
/// @tparam Name Имя query-параметра (например, `"limit"` для `"?limit=50"`).
export
template <detail::extractable_scalar T, fixed_string Name>
class opt_query_param : public from_request {
public:
  using value_type = T;

  /// @brief Имя query-параметра, заданное в шаблонном аргументе.
  static constexpr std::string_view param_name = Name.view();

  /// @brief Извлекает и при наличии разбирает query-параметр из контекста HTTP-запроса.
  /// @param ctx Контекст текущего запроса.
  /// @return Экземпляр `opt_query_param` со значением или `std::nullopt`.
  /// @throws bad_request_error Если параметр присутствует, но имеет некорректный формат.
  static opt_query_param extract(const request_context& ctx) {
    const auto raw = ctx.query().value(param_name);
    if (!raw.has_value()) {
      return opt_query_param(std::nullopt);
    }

    auto parsed = detail::parse_scalar<T>(*raw);
    if (!parsed.has_value()) {
      throw bad_request_error(std::format("invalid format for query parameter '{}'", param_name));
    }

    return opt_query_param(std::move(*parsed));
  }

  /// @brief Проверяет, был ли передан параметр в строке запроса.
  bool has_value() const noexcept {
    return value_.has_value();
  }

  /// @brief Проверяет наличие значения в булевом контексте.
  explicit operator bool() const noexcept {
    return value_.has_value();
  }

  /// @brief Неявно преобразуется к `const std::optional<T>&` для прямой передачи в функции и сервисы.
  operator const std::optional<T>&() const noexcept {
    return value_;
  }

  /// @brief Возвращает внутренний `std::optional<T>`.
  const std::optional<T>& as_optional() const noexcept {
    return value_;
  }

  /// @brief Возвращает ссылку на значение (выбрасывает `std::bad_optional_access`, если пусто).
  const T& value() const {
    return value_.value();
  }

  /// @brief Возвращает извлечённое значение либо `default_value`, если параметр не передан.
  template <typename U>
  T value_or(U&& default_value) const {
    return value_.value_or(std::forward<U>(default_value));
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const T& operator*() const noexcept {
    return *value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const T* operator->() const noexcept {
    return std::addressof(*value_);
  }

private:
  explicit opt_query_param(std::optional<T> val) noexcept(std::is_nothrow_move_constructible_v<std::optional<T>>)
    : value_(std::move(val)) {
  }

private:
  std::optional<T> value_;
};


/// @brief Типизированный экстрактор обязательного HTTP-заголовка.
///
/// Поиск имени заголовка выполняется без учёта регистра.
/// При отсутствии заголовка или ошибке преобразования формата выбрасывает
/// `bad_request_error` (HTTP 400).
///
/// @tparam T Целевой тип (`std::string_view`, `std::string`, `bool`, целочисленный или вещественный тип).
/// @tparam Name Имя HTTP-заголовка (например, `"X-Request-Id"`).
export
template <detail::extractable_scalar T, fixed_string Name>
class header_param : public from_request {
public:
  using value_type = T;

  /// @brief Имя HTTP-заголовка, заданное в шаблонном аргументе.
  static constexpr std::string_view header_name = Name.view();

  /// @brief Извлекает и разбирает заголовок из контекста HTTP-запроса.
  /// @param ctx Контекст текущего запроса.
  /// @return Экземпляр `header_param` с распарсенным значением.
  /// @throws bad_request_error Если заголовок отсутствует или имеет некорректный формат.
  static header_param extract(const request_context& ctx) {
    const auto raw = ctx.request_headers().value(header_name);
    if (!raw.has_value()) {
      throw bad_request_error(std::format("missing required header '{}'", header_name));
    }

    auto parsed = detail::parse_scalar<T>(*raw);
    if (!parsed.has_value()) {
      throw bad_request_error(std::format("invalid format for header '{}'", header_name));
    }

    return header_param(std::move(*parsed));
  }

  /// @brief Возвращает константную ссылку на извлечённое значение.
  const T& value() const noexcept {
    return value_;
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const T& operator*() const noexcept {
    return value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const T* operator->() const noexcept {
    return std::addressof(value_);
  }

  /// @brief Неявное преобразование к константной ссылке на значение типа `T`.
  operator const T&() const noexcept {
    return value_;
  }

private:
  explicit header_param(T val) noexcept(std::is_nothrow_move_constructible_v<T>)
    : value_(std::move(val)) {
  }

private:
  T value_;
};


/// @brief Типизированный экстрактор необязательного HTTP-заголовка.
///
/// Поиск имени заголовка выполняется без учёта регистра. Если заголовок отсутствует,
/// содержит `std::nullopt`; если заголовок присутствует, но его значение невозможно
/// преобразовать в тип `T`, выбрасывает `bad_request_error` (HTTP 400).
///
/// @tparam T Целевой тип (`std::string_view`, `std::string`, `bool`, целочисленный или вещественный тип).
/// @tparam Name Имя HTTP-заголовка (например, `"Authorization"`).
export
template <detail::extractable_scalar T, fixed_string Name>
class opt_header_param : public from_request {
public:
  using value_type = T;

  /// @brief Имя HTTP-заголовка, заданное в шаблонном аргументе.
  static constexpr std::string_view header_name = Name.view();

  /// @brief Извлекает и при наличии разбирает заголовок из контекста HTTP-запроса.
  /// @param ctx Контекст текущего запроса.
  /// @return Экземпляр `opt_header_param` со значением или `std::nullopt`.
  /// @throws bad_request_error Если заголовок присутствует, но имеет некорректный формат.
  static opt_header_param extract(const request_context& ctx) {
    const auto raw = ctx.request_headers().value(header_name);
    if (!raw.has_value()) {
      return opt_header_param(std::nullopt);
    }

    auto parsed = detail::parse_scalar<T>(*raw);
    if (!parsed.has_value()) {
      throw bad_request_error(std::format("invalid format for header '{}'", header_name));
    }

    return opt_header_param(std::move(*parsed));
  }

  /// @brief Проверяет, присутствовал ли заголовок в запросе.
  bool has_value() const noexcept {
    return value_.has_value();
  }

  /// @brief Проверяет наличие значения в булевом контексте.
  explicit operator bool() const noexcept {
    return value_.has_value();
  }

  /// @brief Возвращает внутренний `std::optional<T>`.
  const std::optional<T>& option() const noexcept {
    return value_;
  }

  /// @brief Возвращает ссылку на значение (выбрасывает `std::bad_optional_access`, если пусто).
  const T& value() const {
    return value_.value();
  }

  /// @brief Возвращает извлечённое значение либо `default_value`, если заголовок отсутствует.
  template <typename U>
  T value_or(U&& default_value) const {
    return value_.value_or(std::forward<U>(default_value));
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const T& operator*() const noexcept {
    return *value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const T* operator->() const noexcept {
    return std::addressof(*value_);
  }

private:
  explicit opt_header_param(std::optional<T> val) noexcept(std::is_nothrow_move_constructible_v<std::optional<T>>)
    : value_(std::move(val)) {
  }

private:
  std::optional<T> value_;
};


/// @brief Асинхронный экстрактор тела HTTP-запроса в виде строки `std::string`.
///
/// Вычитывает тело запроса из `ctx.request_body()` с ограничением максимального размера `MaxBytes`.
/// При превышении лимита выбрасывает `http::payload_too_large_error` (HTTP 413).
///
/// @tparam MaxBytes Максимально допустимый размер тела в байтах (по умолчанию 1 МБ).
export
template <std::size_t MaxBytes = 1024 * 1024>
class string_body : public from_request {
public:
  using value_type = std::string;

  /// @brief Максимально допустимый размер тела в байтах
  static constexpr std::size_t max_bytes = MaxBytes;

  /// @brief Асинхронно вычитывает тело запроса в строку.
  /// @param ctx Контекст текущего HTTP-запроса.
  /// @return Экземпляр `string_body` с прочитанным содержимым.
  /// @throws http::payload_too_large_error Если размер тела превышает `MaxBytes`.
  static awaitable<string_body> extract(request_context& ctx) {
    auto& stream = co_await ctx.request_body();
    std::string result;

    std::array<std::byte, 4096> chunk{};
    while (true) {
      const std::size_t n = co_await stream.read(chunk);
      if (n == 0) {
        break;
      }
      if (result.size() + n > MaxBytes) {
        throw payload_too_large_error(
          std::format("request body exceeds maximum allowed size of {} bytes", MaxBytes)
        );
      }
      result.append(reinterpret_cast<const char*>(chunk.data()), n);
    }

    co_return string_body(std::move(result));
  }

  /// @brief Возвращает константную ссылку на прочитанную строку.
  const std::string& value() const noexcept {
    return value_;
  }

  /// @brief Извлекает строку перемещением (для избежания копирования при передаче дальше).
  std::string take() noexcept {
    return std::move(value_);
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const std::string& operator*() const noexcept {
    return value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const std::string* operator->() const noexcept {
    return std::addressof(value_);
  }

  operator std::string_view() const noexcept {
    return value_;
  }

private:
  explicit string_body(std::string val) noexcept
    : value_(std::move(val)) {
  }

private:
  std::string value_;
};


/// @brief Асинхронный экстрактор бинарного тела HTTP-запроса в виде `std::vector<std::byte>`.
///
/// Вычитывает тело запроса из `ctx.request_body()` с ограничением максимального размера `MaxBytes`.
/// При превышении лимита выбрасывает `http::payload_too_large_error` (HTTP 413).
///
/// @tparam MaxBytes Максимально допустимый размер тела в байтах (по умолчанию 1 МБ).
export
template <std::size_t MaxBytes = 1024 * 1024>
class bytes_body : public from_request {
public:
  using value_type = std::vector<std::byte>;

  /// @brief Максимально допустимый размер тела в байтах
  static constexpr std::size_t max_bytes = MaxBytes;

  /// @brief Асинхронно вычитывает бинарное тело запроса.
  /// @param ctx Контекст текущего HTTP-запроса.
  /// @return Экземпляр `bytes_body` с прочитанными байтами.
  /// @throws http::payload_too_large_error Если размер тела превышает `MaxBytes`.
  static awaitable<bytes_body> extract(request_context& ctx) {
    auto& stream = co_await ctx.request_body();
    std::vector<std::byte> result;

    std::array<std::byte, 4096> chunk{};
    while (true) {
      const std::size_t n = co_await stream.read(chunk);
      if (n == 0) {
        break;
      }
      if (result.size() + n > MaxBytes) {
        throw payload_too_large_error(
          std::format("request body exceeds maximum allowed size of {} bytes", MaxBytes)
        );
      }
      result.insert(result.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(n));
    }

    co_return bytes_body(std::move(result));
  }

  /// @brief Возвращает константную ссылку на вектор байт.
  const std::vector<std::byte>& value() const noexcept {
    return value_;
  }

  /// @brief Извлекает вектор байт перемещением.
  std::vector<std::byte> take() noexcept {
    return std::move(value_);
  }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const std::vector<std::byte>& operator*() const noexcept {
    return value_;
  }

  /// @brief Предоставляет доступ к членам извлечённого значения.
  const std::vector<std::byte>* operator->() const noexcept {
    return std::addressof(value_);
  }

  operator std::span<const std::byte>() const noexcept {
    return value_;
  }

private:
  explicit bytes_body(std::vector<std::byte> val) noexcept
    : value_(std::move(val)) {
  }

private:
  std::vector<std::byte> value_;
};


} // namespace conserv::http::server
