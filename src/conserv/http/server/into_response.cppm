export module conserv.http.server:into_response;

import std;
import conserv;
import conserv.http;
import :request_context;


namespace conserv::http::server {


/// @brief Точка кастомизации (trait) для преобразования возвращаемого значения обработчика
///        в HTTP-ответ через `request_context`.
///
/// Специализируйте этот шаблон для своих типов (например, JSON-обёрток), чтобы возвращать
/// их напрямую из обработчиков маршрутов (`awaitable<MyJson>`).
///
/// @tparam T Тип значения, возвращаемого обработчиком маршрута.
///
/// @code
/// struct json_text {
///   std::string payload;
/// };
///
/// template <>
/// struct conserv::http::server::into_response<json_text> {
///   static conserv::awaitable<void> send(request_context& ctx, const json_text& j) {
///     ctx.response_headers().set(conserv::http::known_header::content_type, "application/json");
///     co_await ctx.reply(conserv::http::status::ok, j.payload);
///   }
/// };
/// @endcode
export
template <typename T>
struct into_response;


/// @brief Специализация `into_response` для возврата одного кода состояния HTTP без тела.
export
template <>
struct into_response<http::status> {
  /// @brief Отправляет ответ с кодом состояния `st`, если ответ ещё не был отправлен.
  static awaitable<void> send(request_context& ctx, http::status st) {
    if (!ctx.is_replied()) {
      co_await ctx.reply(st);
    }
  }
};


/// @brief Специализация `into_response` для невладеющего строкового представления `std::string_view`.
///
/// Отправляет ответ `200 OK`, автоматически выставляя `Content-Type: text/plain; charset=utf-8`,
/// если заголовок `Content-Type` не был задан обработчиком ранее.
export
template <>
struct into_response<std::string_view> {
  /// @brief Отправляет текстовое тело `body` со статусом `200 OK`.
  static awaitable<void> send(request_context& ctx, std::string_view body) {
    if (!ctx.is_replied()) {
      if (!ctx.response_headers().value(http::known_header::content_type).has_value()) {
        ctx.response_headers().set(http::known_header::content_type, "text/plain; charset=utf-8");
      }
      co_await ctx.reply(http::status::ok, body);
    }
  }
};


/// @brief Специализация `into_response` для владеющей строки `std::string`.
export
template <>
struct into_response<std::string> {
  /// @brief Отправляет текстовое тело `body` со статусом `200 OK`.
  static awaitable<void> send(request_context& ctx, const std::string& body) {
    co_await into_response<std::string_view>::send(ctx, body);
  }
};


/// @brief Специализация `into_response` для невладеющего бинарного среза `std::span<const std::byte>`.
///
/// Отправляет ответ `200 OK`, автоматически выставляя `Content-Type: application/octet-stream`,
/// если заголовок `Content-Type` не был задан обработчиком ранее.
export
template <>
struct into_response<std::span<const std::byte>> {
  /// @brief Отправляет бинарное тело `body` со статусом `200 OK`.
  static awaitable<void> send(request_context& ctx, std::span<const std::byte> body) {
    if (!ctx.is_replied()) {
      if (!ctx.response_headers().value(http::known_header::content_type).has_value()) {
        ctx.response_headers().set(http::known_header::content_type, "application/octet-stream");
      }
      co_await ctx.reply(http::status::ok, body);
    }
  }
};


/// @brief Специализация `into_response` для владеющего бинарного буфера `std::vector<std::byte>`.
export
template <>
struct into_response<std::vector<std::byte>> {
  /// @brief Отправляет бинарное тело `body` со статусом `200 OK`.
  static awaitable<void> send(request_context& ctx, const std::vector<std::byte>& body) {
    co_await into_response<std::span<const std::byte>>::send(ctx, body);
  }
};


/// @brief Специализация `into_response` для асинхронного потокового генератора `conserv::generator<Chunk>`.
///
/// Потоково передаёт элементы генератора со статусом `200 OK` (с использованием
/// `Transfer-Encoding: chunked`, если не указан `Content-Length`).
///
/// @tparam Chunk Тип элемента генератора (непрерывный диапазон байтов или символов).
export
template <typename Chunk>
requires requires(const Chunk& c) { std::as_bytes(std::span{c}); }
struct into_response<generator<Chunk>> {
  /// @brief Потоково отправляет данные из генератора `gen` со статусом `200 OK`.
  static awaitable<void> send(request_context& ctx, generator<Chunk> gen) {
    if (!ctx.is_replied()) {
      co_await ctx.reply(http::status::ok, std::move(gen));
    }
  }
};


} // namespace conserv::http::server
