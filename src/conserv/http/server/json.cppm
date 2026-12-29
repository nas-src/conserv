export module conserv.http.server:json;

import std;
import conserv;
import conserv.io;
import conserv.http;
import conserv.schema;
import :from_request;
import :into_response;
import :request_context;


namespace conserv::http::server {


/// @brief Асинхронный экстрактор тела HTTP-запроса в формате JSON, напрямую десериализующий его в `T` без DOM.
///
/// Потоково читает тело из `ctx.request_body()` через `http::bounded_read_stream`
/// с ограничением `MaxBytes`. При превышении лимита выбрасывает
/// `http::payload_too_large_error` (HTTP 413); при ошибке парсинга/схемы JSON —
/// `http::bad_request_error` (HTTP 400).
///
/// @tparam T Целевой тип DTO или коллекции (поддерживаемый `conserv::schema::json::decode<T>`).
/// @tparam MaxBytes Максимально допустимый размер тела запроса в байтах (по умолчанию 1 МБ).
///
/// @code
/// app.post("/users", [](json_body<create_user_dto> body) -> awaitable<json_response<user_dto>> {
///   co_return json_response{user_dto{.email = body->email}, http::status::created};
/// });
/// @endcode
export
template <typename T, std::size_t MaxBytes = 1024 * 1024>
class json_body : public from_request {
public:
  using value_type = T;

  /// @brief Максимально допустимый размер JSON-тела в байтах.
  static constexpr std::size_t max_bytes = MaxBytes;

  /// @brief Асинхронно читает и десериализует JSON-тело из `ctx`.
  static awaitable<json_body> extract(request_context& ctx) {
    auto& raw_stream = co_await ctx.request_body();
    http::bounded_read_stream bounded(raw_stream, MaxBytes);

    try {
      co_return json_body(co_await schema::json::decode<T>(bounded));
    } catch (const length_error& err) {
      throw payload_too_large_error(err.what());
    } catch (const schema::schema_error& err) {
      throw bad_request_error(err.what());
    }
  }

  /// @brief Возвращает константную ссылку на десериализованный объект.
  const T& value() const noexcept { return value_; }

  /// @brief Извлекает десериализованный объект перемещением.
  T take() noexcept(std::is_nothrow_move_constructible_v<T>) { return std::move(value_); }

  /// @brief Разыменовывает экстрактор, возвращая константную ссылку на значение.
  const T& operator*() const noexcept { return value_; }

  /// @brief Предоставляет доступ к членам десериализованного объекта.
  const T* operator->() const noexcept { return std::addressof(value_); }

private:
  explicit json_body(T val) noexcept(std::is_nothrow_move_constructible_v<T>)
    : value_(std::move(val)) {
  }

private:
  T value_;
};


/// @brief Типизированный JSON-ответ для возврата из обработчиков маршрутов `router`.
///
/// Потоково сериализует `body` в выходной поток `request_context` чанками по 8 КБ
/// без промежуточного DOM и автоматически выставляет `Content-Type: application/json; charset=utf-8`
/// (если заголовок `Content-Type` не был задан вручную).
///
/// @tparam T Сериализуемый тип (поддерживаемый `conserv::schema::json::encode`).
///
/// @code
/// app.get("/users/{id}", [](path_param<uuid, "id"> id) -> awaitable<json_response<user_dto>> {
///   co_return json_response{user};
/// });
/// @endcode
export
template <typename T>
struct json_response {
  T                            body{};
  http::status                 status = http::status::ok;
  schema::json::encode_options options{};

  json_response() = default;

  explicit json_response(
    T val,
    http::status st = http::status::ok,
    schema::json::encode_options opts = {}
  ) noexcept(std::is_nothrow_move_constructible_v<T>)
    : body(std::move(val))
    , status(st)
    , options(opts) {
  }
};

template <typename T>
json_response(T, http::status = http::status::ok, schema::json::encode_options = {}) -> json_response<T>;


/// @brief Специализация `into_response` для автоматической потоковой отправки `json_response<T>`.
export
template <typename T>
struct into_response<json_response<T>> {
  static awaitable<void> send(request_context& ctx, const json_response<T>& resp) {
    if (ctx.is_replied()) {
      co_return;
    }

    if (!ctx.response_headers().value(http::known_header::content_type).has_value()) {
      ctx.response_headers().set(http::known_header::content_type, "application/json; charset=utf-8");
    }

    auto& out = co_await ctx.reply(resp.status);
    if (ctx.method() == http::method::head) {
      co_return;
    }

    const auto code = static_cast<std::uint16_t>(resp.status);
    if ((code >= 100 && code < 200) || resp.status == http::status::no_content || resp.status == http::status::not_modified) {
      co_return;
    }

    co_await schema::json::encode(resp.body, out, resp.options);
  }
};


} // namespace conserv::http::server
