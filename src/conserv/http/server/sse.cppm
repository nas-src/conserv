export module conserv.http.server:sse;

import std;
import conserv;
import conserv.io;
import :request_context;


namespace conserv::http::server {


/// @brief Событие Server-Sent Events (спецификация WHATWG HTML Living Standard).
///
/// Описывает одно сообщение потока `text/event-stream`. Все строковые поля,
/// кроме `data`, являются необязательными: пустые поля не включаются в кадр.
export
struct sse_event {
  /// @brief Полезная нагрузка события (`data: ...`).
  ///
  /// Если строка содержит переводы строк (`\n` или `\r\n`), она автоматически
  /// разбивается на несколько последовательных строк `data: <line>\n`.
  std::string data;

  /// @brief Необязательный тип события (`event: ...`).
  ///
  /// На стороне браузера перехватывается через `eventSource.addEventListener(event, ...)`.
  /// Если поле пустое, браузер генерирует стандартное событие `message`.
  std::string event;

  /// @brief Необязательный уникальный идентификатор события (`id: ...`).
  ///
  /// Сохраняется клиентом и автоматически передаётся в HTTP-заголовке
  /// `Last-Event-ID` при обрыве и повторном подключении.
  std::string id;

  /// @brief Необязательный интервал переподключения клиента при разрыве связи (`retry: <ms>`).
  std::optional<std::chrono::milliseconds> retry;
};


/// @brief Потоковый писатель событий Server-Sent Events поверх `request_context`.
///
/// Инкапсулирует настройку обязательных HTTP-заголовков (`Content-Type: text/event-stream; charset=utf-8`,
/// `Cache-Control: no-cache`, `X-Accel-Buffering: no`), форматирование кадров по стандарту SSE
/// и принудительный сброс буферов записи в сеть (`flush()`) после каждого события.
///
/// @note Тип не владеет нижележащим потоком ответа (хранит ссылку) и является некопируемым (`move-only`).
///
/// @code
/// app.get("/events", [](request_context& ctx) -> awaitable<void> {
///   auto sse = co_await sse_writer::open(ctx);
///   co_await sse.comment("connected");
///   co_await sse.send(R"({"status":"ready"})", "status", "1");
/// });
/// @endcode
export
class sse_writer {
public:
  /// @brief Устанавливает заголовки `text/event-stream`, отправляет ответ `200 OK`
  ///        и возвращает готовый экземпляр `sse_writer`.
  ///
  /// Немедленно сбрасывает стартовую строку и заголовки ответа в сеть (`flush()`),
  /// чтобы клиентское соединение `EventSource` перешло в состояние `OPEN` до отправки первого события.
  ///
  /// @param ctx Активный контекст обработки HTTP-запроса.
  /// @return Инициализированный объект `sse_writer` для ручной отправки событий.
  /// @throws conserv::logic_error Если ответ `ctx.reply()` уже был отправлен ранее.
  /// @throws conserv::system_error При сетевой ошибке отправки заголовков.
  static awaitable<sse_writer> open(request_context& ctx);

  /// @brief Потоково отправляет события из асинхронного генератора `conserv::generator<sse_event>`.
  ///
  /// Открывает SSE-поток через `open(ctx)` и последовательно передаёт каждое событие
  /// из `events` в сеть до исчерпания генератора или отключения клиента.
  /// Для `HEAD`-запросов отправляет только заголовки и не запускает генератор.
  ///
  /// @param ctx Активный контекст обработки HTTP-запроса.
  /// @param events Асинхронный генератор событий `sse_event`.
  /// @throws conserv::logic_error Если ответ `ctx.reply()` уже был отправлен ранее.
  /// @throws conserv::system_error При разрыве соединения клиентом или ошибке записи.
  static awaitable<void> stream(request_context& ctx, generator<sse_event> events);

public:
  sse_writer(const sse_writer&) = delete;
  sse_writer& operator=(const sse_writer&) = delete;

  /// @brief Конструктор перемещения.
  sse_writer(sse_writer&& rhs) noexcept;

  /// @brief Оператор перемещающего присваивания.
  sse_writer& operator=(sse_writer&& rhs) noexcept;

  /// @brief Форматирует и отправляет структурированное SSE-событие в поток ответа,
  ///        немедленно сбрасывая буферы в сокет (`flush()`).
  /// @param ev Структура с полями события (`data`, `event`, `id`, `retry`).
  /// @throws conserv::system_error При ошибке записи в поток или закрытии соединения клиентом.
  awaitable<void> send(const sse_event& ev);

  /// @brief Отправляет SSE-событие из строковых представлений без создания `sse_event`.
  /// @param data Полезная нагрузка события (многострочный текст разбивается по `\n`).
  /// @param event Необязательный тип события (`event: ...`).
  /// @param id Необязательный идентификатор события (`id: ...`).
  /// @throws conserv::system_error При ошибке записи в поток или закрытии соединения клиентом.
  awaitable<void> send(std::string_view data, std::string_view event = {}, std::string_view id = {});

  /// @brief Отправляет SSE-комментарий (`: <text>\n\n`) и немедленно сбрасывает буфер в сокет.
  ///
  /// Игнорируется клиентским `EventSource`, но предотвращает разрыв долгоживущего
  /// соединения по таймауту неактивности на промежуточных прокси-серверах (Nginx, Envoy, ALB).
  ///
  /// @param text Текст комментария (не должен содержать символов перевода строки `\n` / `\r`).
  /// @throws conserv::system_error При ошибке записи в поток или закрытии соединения клиентом.
  awaitable<void> comment(std::string_view text = "ping");

private:
  explicit sse_writer(io::write_stream& body_out) noexcept;

  void format_sse_fields(
    std::string_view data,
    std::string_view event,
    std::string_view id,
    std::optional<std::chrono::milliseconds> retry
  );

private:
  io::write_stream* body_out_ = nullptr;
  std::string       buf_;
};


} // namespace conserv::http::server
