export module conserv.db.pg:wire;

import std;
import conserv;
import conserv.io;
import conserv.db;


namespace conserv::db::pg::detail {


using oid_t = std::uint32_t;

/// @brief Стандартные OID типов данных PostgreSQL (из системного каталога `pg_type`).
namespace pg_oid {
  inline constexpr oid_t unspecified       = 0;    ///< Неуказанный тип (сервер выведет самостоятельно).
  inline constexpr oid_t bool_type         = 16;   ///< `boolean` (`bool`).
  inline constexpr oid_t bytea             = 17;   ///< `bytea` (бинарный массив байтов).
  inline constexpr oid_t int8              = 20;   ///< `bigint` (`int64`).
  inline constexpr oid_t int2              = 21;   ///< `smallint` (`int16`).
  inline constexpr oid_t int4              = 23;   ///< `integer` (`int32`).
  inline constexpr oid_t text              = 25;   ///< `text` (строка UTF-8).
  inline constexpr oid_t json              = 114;  ///< `json`.
  inline constexpr oid_t float4            = 700;  ///< `real` (`float`).
  inline constexpr oid_t float8            = 701;  ///< `double precision` (`double`).
  inline constexpr oid_t varchar           = 1043; ///< `character varying` (`varchar`).
  inline constexpr oid_t timestamp         = 1114; ///< `timestamp without time zone`.
  inline constexpr oid_t timestamptz       = 1184; ///< `timestamp with time zone`.
  inline constexpr oid_t date              = 1082; ///< `date` (количество дней с 2000-01-01).
  inline constexpr oid_t numeric           = 1700; ///< `numeric` / `decimal`.
  inline constexpr oid_t uuid              = 2950; ///< `uuid` (128 бит).
  inline constexpr oid_t jsonb             = 3802; ///< `jsonb`.
  inline constexpr oid_t int4range         = 3904; ///< `int4range`.
  inline constexpr oid_t numrange          = 3906; ///< `numrange`.
  inline constexpr oid_t tsrange           = 3908; ///< `tsrange`.
  inline constexpr oid_t tstzrange         = 3910; ///< `tstzrange`.
  inline constexpr oid_t daterange         = 3912; ///< `daterange`.
  inline constexpr oid_t int8range         = 3926; ///< `int8range`.
  inline constexpr oid_t bool_array        = 1000; ///< `boolean[]` (массив логических значений).
  inline constexpr oid_t bytea_array       = 1001; ///< `bytea[]` (массив бинарных буферов).
  inline constexpr oid_t int2_array        = 1005; ///< `smallint[]` (массив 16-битных целых).
  inline constexpr oid_t int4_array        = 1007; ///< `integer[]` (массив 32-битных целых).
  inline constexpr oid_t text_array        = 1009; ///< `text[]` (массив строк UTF-8).
  inline constexpr oid_t varchar_array     = 1015; ///< `varchar[]` (массив строк переменной длины).
  inline constexpr oid_t int8_array        = 1016; ///< `bigint[]` (массив 64-битных целых).
  inline constexpr oid_t float4_array      = 1021; ///< `real[]` (массив 32-битных чисел с плавающей точкой).
  inline constexpr oid_t float8_array      = 1022; ///< `double precision[]` (массив 64-битных чисел с плавающей точкой).
  inline constexpr oid_t timestamp_array   = 1115; ///< `timestamp without time zone[]` (массив меток времени без часового пояса).
  inline constexpr oid_t date_array        = 1182; ///< `date[]` (массив календарных дат).
  inline constexpr oid_t timestamptz_array = 1185; ///< `timestamp with time zone[]` (массив меток времени с часовым поясом).
  inline constexpr oid_t uuid_array        = 2951; ///< `uuid[]` (массив 128-битных идентификаторов UUID).
} // namespace pg_oid


/// @brief Метаданные одной колонки результата из сообщения `RowDescription` (`'T'`).
struct column_meta {
  std::string  name;                        ///< Имя колонки в результате запроса.
  oid_t        type_oid = pg_oid::unspecified; ///< OID типа данных колонки в PostgreSQL.
  std::int16_t format_code = 0;             ///< Формат данных: `0` — текстовый, `1` — бинарный.
};


/// @brief Состояние транзакции на стороне сервера PostgreSQL (из сообщения `ReadyForQuery` `'Z'`).
enum class tx_status : char {
  idle     = 'I', ///< Соединение вне блока транзакции.
  in_block = 'T', ///< Внутри активного блока транзакции.
  failed   = 'E', ///< Внутри прерванной транзакции с ошибкой (ожидается `ROLLBACK`).
};


/// @brief Одно входящее сообщение протокола PostgreSQL v3.0 от сервера.
struct backend_message {
  char                       tag = 0;      ///< Однобайтовый идентификатор типа сообщения (`'T'`, `'D'`, `'E'`, `'Z'` и т. д.).
  std::span<const std::byte> payload{};    ///< Полезная нагрузка сообщения (без 5-байтного заголовка).
};


/// @brief Сетевой транспортный канал PostgreSQL v3.0 поверх `conserv::io` потоков.
///
/// Объединяет `io::tcp_stream`, обёртку таймаутов `io::timeout_rw_stream`,
/// буферизованный читатель `io::buffered_read_stream` и буферизованный писатель
/// `io::buffered_write_stream` для конвейерной отправки сообщений Extended Query Protocol
/// за минимальное число системных вызовов.
///
/// @note Тип является некопируемым и неперемещаемым (`non-movable`), так как внутренние
///       декораторы потоков хранят ссылки друг на друга; размещается внутри `connection_impl`.
class wire_channel {
public:
  /// @brief Создаёт транспортный канал поверх подключённого TCP-сокета.
  /// @param stream Установленный `io::tcp_stream` (перемещается в канал).
  /// @param read_timeout Таймаут на чтение порции данных из сокета (`<= 0ms` — без таймаута).
  /// @param write_timeout Таймаут на запись порции данных в сокет (`<= 0ms` — без таймаута).
  explicit wire_channel(
    io::tcp_stream stream,
    std::chrono::milliseconds read_timeout = std::chrono::seconds{30},
    std::chrono::milliseconds write_timeout = std::chrono::seconds{10}
  );

  wire_channel(const wire_channel&) = delete;
  wire_channel& operator=(const wire_channel&) = delete;

  wire_channel(wire_channel&&) = delete;
  wire_channel& operator=(wire_channel&&) = delete;

  /// @brief Асинхронно читает следующее сообщение от сервера (`[1 байт tag][4 байта length BE][payload]`).
  /// @return Заголовок и срез полезной нагрузки сообщения.
  /// @warning Возвращаемый `backend_message::payload` ссылается на внутренний буфер `payload_buf_`
  ///          и остаётся валидным только до следующего вызова `read_message()`.
  /// @throws conserv::db::database_error При разрыве соединения или некорректной длине кадра.
  /// @throws conserv::timeout_error При превышении таймаута чтения.
  awaitable<backend_message> read_message();

  /// @brief Асинхронно отправляет все накопленные в `writer_` сообщения одним системным вызовом.
  awaitable<void> flush();

  /// @brief Проверяет, жив ли сокет и пуст ли буфер непрочитанных входящих данных.
  bool is_healthy() const noexcept;

  /// @brief Принудительно закрывает нижележащий TCP-сокет.
  void close() noexcept;

  /// @brief Записывает начальный пакет `StartupMessage` (без тега, версия протокола `3.0`).
  awaitable<void> write_startup(
    std::string_view user,
    std::string_view database,
    std::string_view app_name = "conserv"
  );

  /// @brief Записывает ответ аутентификации `PasswordMessage` (`'p'`) для `cleartext` или `MD5`.
  awaitable<void> write_password_message(std::string_view payload);

  /// @brief Записывает первый ответ SASL-аутентификации `SASLInitialResponse` (`'p'`).
  awaitable<void> write_sasl_initial(std::string_view mechanism, std::string_view initial_response);

  /// @brief Записывает последующий ответ SASL-аутентификации `SASLResponse` (`'p'`).
  awaitable<void> write_sasl_response(std::string_view response);

  /// @brief Записывает сообщение `Parse` (`'P'`) для разбора SQL-запроса и привязки OID параметров.
  awaitable<void> write_parse(
    std::string_view stmt_name,
    std::string_view sql,
    std::span<const oid_t> param_oids
  );

  /// @brief Записывает сообщение `Bind` (`'B'`) со значениями параметров для портала.
  awaitable<void> write_bind(
    std::string_view portal_name,
    std::string_view stmt_name,
    const std::vector<db::value>& params
  );

  /// @brief Записывает сообщение `Describe` (`'D'`) для портала (`'P'`) или выражения (`'S'`).
  awaitable<void> write_describe(char target_type, std::string_view name = "");

  /// @brief Записывает сообщение `Execute` (`'E'`) для портала (`max_rows = 0` означает все строки).
  awaitable<void> write_execute(std::string_view portal_name = "", std::int32_t max_rows = 0);

  /// @brief Записывает сообщение `Flush` (`'H'`), побуждающее сервер немедленно отправить ответы без закрытия портала.
  awaitable<void> write_flush();

  /// @brief Записывает сообщение `Close` (`'C'`) для освобождения портала (`'P'`) или выражения (`'S'`).
  awaitable<void> write_close(char target_type, std::string_view name = "");

  /// @brief Записывает сообщение `Sync` (`'S'`) для завершения цикла Extended Query и синхронизации транзакции.
  awaitable<void> write_sync();

  /// @brief Записывает сообщение `Terminate` (`'X'`) перед штатным закрытием соединения.
  awaitable<void> write_terminate();

private:
  void buf_i16(std::int16_t v);
  void buf_i32(std::int32_t v);
  void buf_u32(std::uint32_t v);
  void buf_cstring(std::string_view s);
  void buf_bytes(std::span<const std::byte> data);

  awaitable<void> commit_frame_with_tag(char tag);

private:
  io::tcp_stream            stream_;
  io::timeout_rw_stream     timed_stream_;
  io::buffered_read_stream  reader_;
  io::buffered_write_stream writer_;
  std::vector<std::byte>    payload_buf_{};
  std::vector<std::byte>    frame_buf_{};
};


/// @brief Выводит список OID типов PostgreSQL из вектора параметров `db::value`.
std::vector<oid_t> infer_param_oids(const std::vector<db::value>& params);

/// @brief Форматирует значение `db::value` в элемент текстового литерала PostgreSQL
///        (для массивов `"{...}"` и диапазонов `"[a,b)"`).
std::string format_literal_element(const db::value& raw);

/// @brief Разбирает полезную нагрузку `RowDescription` (`'T'`) в вектор метаданных колонок.
std::vector<column_meta> parse_row_description(std::span<const std::byte> payload);

/// @brief Разбирает полезную нагрузку `DataRow` (`'D'`) в объект `db::row` согласно метаданным колонок.
db::row parse_data_row(
  std::span<const std::byte> payload,
  std::span<const column_meta> columns,
  const db::row::column_names_ptr& column_names
);

/// @brief Извлекает количество затронутых строк из тега `CommandComplete` (`'C'`) (например, `"INSERT 0 5"` -> `5`).
std::uint64_t parse_command_complete(std::span<const std::byte> payload);

/// @brief Преобразует `ErrorResponse` (`'E'`) в исключение `db::constraint_error` (`SQLSTATE 23xxx`) или `db::database_error`.
[[noreturn]] void throw_pg_error_response(std::span<const std::byte> payload);


} // namespace conserv::db::pg::detail
