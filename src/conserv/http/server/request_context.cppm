export module conserv.http.server:request_context;

import std;
import conserv;
import conserv.io;
import conserv.http;
import :path_params;


namespace conserv::http::server {


/// @brief Контекст обработки HTTP-запроса и формирования ответа в рамках соединения.
///
/// Инкапсулирует буферизованное чтение и запись поверх `io::rw_stream`, разбор стартовой
/// строки и заголовков запроса, декодирование URI (`path` и `query`), управление потоками
/// тела (`Content-Length` / `Transfer-Encoding: chunked`) и логику `keep-alive`.
///
/// @note Экземпляр переиспользуется между последовательными запросами в одном
///       `keep-alive` соединении для минимизации динамических аллокаций.
export
class request_context {
public:
  /// @brief Размер внутренних буферов чтения и записи по умолчанию (8 КБ).
  static constexpr std::size_t default_buffer_size = 8 * 1024;

  /// @brief Создаёт контекст поверх двунаправленного потока соединения.
  /// @param stream Поток соединения (должен оставаться валидным во время работы контекста).
  /// @param buffer_size Размер внутренних буферов чтения и записи.
  explicit request_context(io::rw_stream& stream, std::size_t buffer_size = default_buffer_size);

  request_context(const request_context&) = delete;
  request_context& operator=(const request_context&) = delete;

  /// @brief Возвращает HTTP-метод текущего запроса.
  http::method method() const noexcept;

  /// @brief Возвращает версию протокола HTTP текущего запроса.
  http::version version() const noexcept;

  /// @brief Возвращает исходный (недекодированный) request-target (например, `"/users/42?active=1"`).
  std::string_view target() const noexcept;

  /// @brief Возвращает URL-декодированный путь запроса без query-части (например, `"/users/42"`).
  std::string_view path() const noexcept;

  /// @brief Возвращает распарсенные URL-декодированные параметры строки запроса.
  const http::query_view& query() const noexcept;

  /// @brief Возвращает параметры пути, извлечённые маршрутизатором из URL текущего запроса (только для чтения).
  /// @return Константная ссылка на контейнер `path_params`.
  const path_params& params() const noexcept;

  /// @brief Возвращает заголовки входящего HTTP-запроса.
  const http::headers_view& request_headers() const noexcept;

  /// @brief Возвращает поток для чтения тела входящего HTTP-запроса.
  ///
  /// Если клиент передал заголовок `Expect: 100-continue`, при первом обращении
  /// к этому методу сервер автоматически отправит промежуточный ответ `100 Continue`.
  awaitable<io::read_stream&> request_body();

  /// @brief Возвращает заголовки исходящего HTTP-ответа (только для чтения).
  const http::headers& response_headers() const noexcept;

  /// @brief Возвращает заголовки исходящего HTTP-ответа для модификации до вызова `reply()`.
  http::headers& response_headers() noexcept;

  /// @brief Проверяет, были ли уже отправлены стартовая строка и заголовки ответа.
  /// @return `true`, если метод `reply()` уже был вызван для текущего запроса; иначе `false`.
  bool is_replied() const noexcept;

  /// @brief Возвращает HTTP-статус отправленного ответа (до вызова `reply()` возвращает `http::status::ok`).
  http::status response_status() const noexcept;

  /// @brief Отправляет статусную строку и заголовки ответа, возвращая поток для записи тела.
  ///
  /// Автоматически добавляет заголовок `Connection` (если не задан вручную) и выбирает
  /// подходящий режим передачи тела (`empty`, `fixed` по `Content-Length` или `chunked`).
  ///
  /// @param status Код состояния HTTP-ответа.
  /// @return Ссылка на поток записи тела ответа.
  /// @throws logic_error При повторном вызове `reply()` в рамках одного запроса.
  awaitable<io::write_stream&> reply(http::status status);

  /// @brief Потоково отправляет HTTP-ответ, считывая данные из произвольного `io::read_stream`.
  ///
  /// Автоматически выбирает `Transfer-Encoding: chunked` (если в `response_headers()` не задан
  /// `Content-Length`) или `fixed_write_stream`. Для `HEAD`-запросов и статусов без тела
  /// отправляются только заголовки, а поток `body` не читается.
  ///
  /// @param status Код состояния HTTP-ответа.
  /// @param body Источник данных тела ответа.
  /// @throws logic_error При повторном вызове `reply()` в рамках одного запроса.
  awaitable<void> reply(http::status status, io::read_stream& body);

  /// @brief Отправляет HTTP-ответ с готовым бинарным телом.
  ///
  /// Автоматически выставляет `Content-Length`, отправляет заголовки и записывает тело.
  ///
  /// @param status Код состояния HTTP-ответа.
  /// @param body Буфер байт тела ответа.
  awaitable<void> reply(http::status status, std::span<const std::byte> body);

  /// @brief Отправляет HTTP-ответ с готовым текстовым телом.
  /// @param status Код состояния HTTP-ответа.
  /// @param body Строка тела ответа.
  awaitable<void> reply(http::status status, std::string_view body);

  /// @brief Потоково отправляет HTTP-ответ, считывая чанки из асинхронного генератора.
  ///
  /// Автоматически оборачивает `gen` в `io::generator_stream` и передаёт данные в поток
  /// ответа (используя `Transfer-Encoding: chunked`, если в `response_headers()` не задан
  /// `Content-Length`). Для `HEAD`-запросов и статусов без тела (`204`, `304`, `1xx`)
  /// отправляются только заголовки, а генератор не запускается.
  ///
  /// @tparam Chunk Тип элемента генератора (непрерывный диапазон байтов или символов,
  ///               например `std::string` или `std::vector<std::byte>`).
  /// @param status Код состояния HTTP-ответа.
  /// @param gen Экземпляр асинхронного генератора `conserv::generator<Chunk>`.
  /// @throws logic_error При повторном вызове `reply()` в рамках одного запроса.
  template <typename Chunk>
  requires requires(const Chunk& c) {
    std::as_bytes(std::span{c});
  }
  awaitable<void> reply(http::status status, generator<Chunk> gen) {
    io::generator_stream stream(std::move(gen));
    co_await reply(status, stream);
  }

private:
  /// @brief Читает и разбирает следующий HTTP-запрос из соединения.
  /// @param max_header_size Максимально допустимый размер стартовой строки и всех заголовков (в байтах).
  /// @return `true`, если запрос успешно прочитан; `false`, если клиент штатно закрыл соединение на границе запросов.
  awaitable<bool> read_next_request(std::size_t max_header_size);

  /// @brief Завершает текущую транзакцию (отправляет ответ по умолчанию, дочитывает тело, сбрасывает буфер).
  /// @param max_drain_bytes Максимальный объём непрочитанного тела, который можно дочитать для сохранения `keep-alive`.
  /// @return `true`, если соединение можно безопасно переиспользовать для следующего `keep-alive` запроса.
  awaitable<bool> finish_transaction(std::size_t max_drain_bytes);

  /// @brief Дочитывает непрочитанный остаток тела входящего запроса для сохранения соединения `keep-alive`.
  /// @param max_drain_bytes Предельный объём данных для вычитывания (в байтах).
  /// @return `true`, если достигнут конец тела (`EOF`) в пределах лимита; `false`, если лимит превышен.
  awaitable<bool> drain_request_body(std::size_t max_drain_bytes);

  /// @brief Сбрасывает состояние контекста перед обработкой следующего запроса в соединении.
  void reset_state() noexcept;

  /// @brief Разбирает стартовую строку HTTP-запроса (`METHOD request-target HTTP/1.x`).
  bool parse_first_line(std::string_view line);

  /// @brief Определяет, должно ли соединение оставаться открытым после текущего запроса.
  bool resolve_keep_alive() const noexcept;

  /// @brief Инициализирует поток чтения тела запроса согласно заголовкам `Content-Length` или `Transfer-Encoding`.
  bool setup_request_body();

private:
  friend class listener;
  friend class router;

  using request_body_variant = std::variant<
    http::empty_read_stream,
    http::fixed_read_stream,
    http::chunked_read_stream
  >;

  using response_body_variant = std::variant<
    http::empty_write_stream,
    http::fixed_write_stream,
    http::chunked_write_stream
  >;

  io::buffered_read_stream  reader_;
  io::buffered_write_stream writer_;

  http::method              method_ = http::method::get;
  http::version             version_ = http::version::http_1_1;
  std::string               target_;
  std::string               decoded_path_;
  path_params               path_params_;
  http::query_view          query_;
  std::string               request_headers_buffer_;
  http::headers_view        request_headers_;
  request_body_variant      request_body_;

  http::status              response_status_ = http::status::ok;
  http::headers             response_headers_;
  response_body_variant     response_body_;
  std::string               response_head_buffer_;

  bool                      replied_ = false;
  bool                      close_connection_ = false;
  bool                      expect_continue_pending_ = false;
};


} // namespace conserv::http::server
