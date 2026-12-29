export module conserv.db.pg:connection;


import std;
import conserv;
import conserv.io;
import conserv.db;


namespace conserv::db::pg {
namespace detail {

struct connection_impl;

} // namespace detail


/// @brief Уровень изоляции транзакции в PostgreSQL.
export
enum class isolation_level : std::uint8_t {
  read_committed,  ///< `READ COMMITTED` (уровень по умолчанию в PostgreSQL).
  repeatable_read, ///< `REPEATABLE READ`.
  serializable,    ///< `SERIALIZABLE`.
};


/// @brief Конфигурация подключения к серверу PostgreSQL.
export
struct connection_config {
  /// @brief Имя хоста или IP-адрес сервера PostgreSQL.
  std::string host = "127.0.0.1";

  /// @brief TCP-порт сервера PostgreSQL (по умолчанию `5432`).
  std::uint16_t port = 5432;

  /// @brief Имя пользователя БД.
  std::string user = "postgres";

  /// @brief Пароль пользователя БД (поддерживаются `trust`, `cleartext`, `MD5` и `SCRAM-SHA-256`).
  std::string password;

  /// @brief Имя подключаемой базы данных.
  std::string database = "postgres";

  /// @brief Имя приложения (`application_name` в `pg_stat_activity`).
  std::string application_name = "conserv";

  /// @brief Таймаут установки TCP-соединения и выполнения рукопожатия.
  std::chrono::milliseconds connect_timeout = std::chrono::seconds{10};

  /// @brief Таймаут ожидания данных при чтении из сокета (`<= 0ms` — без таймаута).
  std::chrono::milliseconds read_timeout = std::chrono::seconds{30};

  /// @brief Таймаут ожидания при отправке данных в сокет (`<= 0ms` — без таймаута).
  std::chrono::milliseconds write_timeout = std::chrono::seconds{10};
};


export
class transaction;


/// @brief Асинхронное соединение с PostgreSQL поверх `conserv::io::tcp_stream` (протокол v3.0).
///
/// Обеспечивает конвейерную отправку запросов Extended Query Protocol (`Parse` + `Bind` + `Describe` + `Execute` + `Sync`),
/// бинарное кодирование/декодирование типов (`uuid`, `int64`, `double`, `bool`, `bytea`, `timestamptz`),
/// постраничную потоковую выгрузку через порталы (`stream` / `stream_as<T>`) и RAII-транзакции.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
export
class connection : public db::query_ops<connection> {
public:
  /// @brief Асинхронно устанавливает TCP-соединение с PostgreSQL и выполняет аутентификацию.
  /// @param config Параметры подключения к серверу.
  /// @return Готовое к работе соединение `connection`.
  /// @throws conserv::db::database_error При ошибке подключения, аутентификации или отклонении сервером.
  static awaitable<connection> connect(connection_config config = {});

public:
  connection(const connection&) = delete;
  connection& operator=(const connection&) = delete;

  connection(connection&&) noexcept = default;
  connection& operator=(connection&&) noexcept = default;

  /// @brief Закрывает соединение (при разрушении последнего владельца).
  ~connection() = default;

  /// @brief Проверяет, находится ли соединение в рабочем состоянии (не разорвано и готово к запросам).
  bool is_healthy() const noexcept;

  /// @brief Начинает новую транзакцию с заданным уровнем изоляции.
  /// @param level Уровень изоляции транзакции (по умолчанию `isolation_level::read_committed`).
  /// @param read_only Если `true`, открывает транзакцию в режиме `READ ONLY`.
  /// @return RAII-объект `transaction`.
  awaitable<transaction> begin(
    isolation_level level = isolation_level::read_committed,
    bool read_only = false
  );

  /// @brief Отправляет сообщение `Terminate` ('X') и закрывает TCP-сокет.
  awaitable<void> close();

private:
  friend class db::query_ops<connection>;
  friend class transaction;
  friend class pooled_connection;

  explicit connection(std::shared_ptr<detail::connection_impl> impl) noexcept;

  awaitable<std::uint64_t> execute_raw(std::string_view sql, std::vector<db::value> params);
  awaitable<std::vector<db::row>> query_raw(std::string_view sql, std::vector<db::value> params);
  generator<db::row*> stream_raw(std::string sql, std::vector<db::value> params);

  awaitable<std::uint64_t> execute_unlocked(std::string_view sql, std::vector<db::value> params);
  awaitable<std::vector<db::row>> query_unlocked(std::string_view sql, std::vector<db::value> params);
  generator<db::row*> stream_unlocked(std::string sql, std::vector<db::value> params);

private:
  std::shared_ptr<detail::connection_impl> impl_;
};


} // namespace conserv::db::pg
