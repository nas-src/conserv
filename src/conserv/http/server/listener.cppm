export module conserv.http.server:listener;

import std;
import conserv;
import conserv.io;
import conserv.tls;
import :request_context;


namespace conserv::http::server {


export
class router;


/// @brief Конфигурация параметров и лимитов HTTP-сервера.
export
struct listener_config {
  /// @brief Максимальное количество одновременно обслуживаемых TCP-соединений.
  std::size_t max_connections = 1024;

  /// @brief Размер буферов чтения и записи (в байтах) на каждое соединение.
  std::size_t buffer_size = request_context::default_buffer_size;

  /// @brief Максимальный допустимый размер стартовой строки и всех заголовков запроса (в байтах).
  std::size_t max_header_size = 16 * 1024;

  /// @brief Максимальный объём непрочитанного тела запроса, который сервер готов дочитать для сохранения keep-alive.
  std::size_t max_drain_bytes = 64 * 1024;

  /// @brief Таймаут ожидания данных при чтении из сокета (`<= 0ms` — без таймаута).
  std::chrono::milliseconds read_timeout = std::chrono::seconds{60};

  /// @brief Таймаут ожидания при отправке данных в сокет (`<= 0ms` — без таймаута).
  std::chrono::milliseconds write_timeout = std::chrono::seconds{60};

  /// @brief TLS-контекст сервера; `nullptr` — обычный HTTP без TLS.
  std::shared_ptr<const tls::server_context> tls;

  /// @brief Таймаут выполнения TLS handshake (`<= 0ms` — без таймаута).
  std::chrono::milliseconds tls_handshake_timeout = std::chrono::seconds{10};
};


/// @brief Асинхронный многопоточный HTTP/1.1 сервер поверх `conserv::io::tcp_listener`.
///
/// Принимает входящие TCP-подключения в корутине `run()`, ограничивает параллелизм
/// через `conserv::semaphore`, поддерживает `keep-alive` соединения, таймауты чтения/записи
/// и корректную остановку (`graceful shutdown`) через `stop()`.
///
/// @note Тип является некопируемым и неперемещаемым (`non-copyable`, `non-movable`).
///
/// @code
/// auto listener = conserv::io::tcp_listener::bind(conserv::io::ip_address::any(), 8080);
/// conserv::http::server::listener srv(std::move(listener), [](auto& ctx) -> conserv::awaitable<void> {
///   co_await ctx.reply(conserv::http::status::ok, "Hello, conserv!");
/// });
///
/// co_await srv.run();
/// @endcode
export
class listener {
public:
  /// @brief Сигнатура асинхронного обработчика HTTP-запросов.
  using request_handler = std::function<awaitable<void>(request_context&)>;

  /// @brief Создаёт HTTP-сервер с привязанным слушающим сокетом и обработчиком запросов.
  /// @param tcp_listener Готовый к приёму подключений `tcp_listener` (перемещается в сервер).
  /// @param handler Пользовательский обработчик входящих запросов.
  /// @param config Конфигурация лимитов и таймаутов сервера.
  /// @throws conserv::invalid_argument Если `handler` пуст или `max_connections == 0`.
  listener(io::tcp_listener tcp_listener, request_handler handler, listener_config config = {});

  /// @brief Создаёт HTTP-сервер с привязанным слушающим сокетом и маршрутизатором.
  ///
  /// Связывает `listener` с маршрутизатором `r` по ссылке (через `r.as_handler()`),
  /// поэтому экземпляр `r` должен оставаться валидным в течение всего времени работы сервера.
  ///
  /// @param tcp_listener Готовый к приёму подключений `tcp_listener` (перемещается в сервер).
  /// @param r Экземпляр маршрутизатора `router` с настроенными маршрутами и `middleware`.
  /// @param config Конфигурация лимитов и таймаутов сервера.
  /// @throws conserv::invalid_argument Если `max_connections == 0`.
  listener(io::tcp_listener tcp_listener, const router& r, listener_config config = {});

  /// @brief Останавливает приём новых подключений при разрушении сервера.
  ~listener();

  listener(const listener&) = delete;
  listener& operator=(const listener&) = delete;

  /// @brief Возвращает локальный порт, на котором слушает сервер.
  std::uint16_t local_port() const;

  /// @brief Возвращает текущее количество активных клиентских соединений.
  std::size_t active_connections() const noexcept;

  /// @brief Запускает основной цикл приёма и обработки входящих HTTP-соединений.
  ///
  /// Работает до вызова `stop()` или отмены через внешний `std::stop_token` корутины.
  /// При остановке прекращает приём новых клиентов и дожидается завершения всех активных соединений.
  ///
  /// @throws conserv::logic_error Если `run()` уже запущен.
  awaitable<void> run();

  /// @brief Инициирует остановку сервера (graceful shutdown).
  ///
  /// Потокобезопасен: может быть вызван из любого потока или из обработчика сигналов.
  void stop() noexcept;

private:
  task handle_connection(io::tcp_stream stream, semaphore_guard conn_guard);
  awaitable<void> serve_connection(io::rw_stream& stream);
  awaitable<tls::ssl_stream> accept_tls(io::rw_stream& stream);
  void on_connection_finished() noexcept;
  awaitable<void> try_send_error_response(request_context& ctx, http::status code, std::string_view message);

private:
  io::tcp_listener          tcp_listener_;
  request_handler           handler_;
  listener_config           config_;
  semaphore                 conn_semaphore_;
  std::stop_source          stop_source_;
  std::atomic<bool>         running_ = false;
  std::atomic<std::size_t>  active_connections_ = 0;
  std::mutex                shutdown_mutex_;
  event_loop*               shutdown_loop_ = nullptr;
  std::coroutine_handle<>   shutdown_waiter_;
};


} // namespace conserv::http::server