export module conserv.db.sqlite:connection;

import std;
import conserv;
import conserv.db;


namespace conserv::db::sqlite {
namespace detail {

struct connection_impl;

} // namespace detail


/// @brief Конфигурация подключения к базе данных SQLite.
export
struct connection_config {
  /// @brief Путь к файлу БД (`"data.db"`), `":memory:"` или URI.
  std::string path = ":memory:";

  /// @brief Включать ли режим журналирования Write-Ahead Logging (`PRAGMA journal_mode = WAL`) для файловых БД.
  bool enable_wal = true;

  /// @brief Включать ли проверку внешних ключей (`PRAGMA foreign_keys = ON`).
  bool foreign_keys = true;

  /// @brief Время ожидания разблокировки БД при конкурентной записи (`PRAGMA busy_timeout`).
  std::chrono::milliseconds busy_timeout = std::chrono::seconds{5};

  /// @brief Пул потоков для выполнения блокирующих вызовов SQLite (по умолчанию `thread_pool_executor::global()`).
  thread_pool_executor* executor = nullptr;
};


export
class transaction;


/// @brief Асинхронное соединение с базой данных SQLite поверх `thread_pool_executor`.
///
/// Обеспечивает неблокирующее выполнение SQL-запросов, автоматический маппинг строк
/// в пользовательские структуры (`query_as<T>`), потоковую выгрузку больших выборок
/// через `conserv::generator<db::row*>` (`stream`) / `conserv::generator<T>` (`stream_as<T>`)
/// и поддержку RAII-транзакций.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///       Внутренний семафор гарантирует последовательный доступ к дескриптору `sqlite3*`
///       при конкурентных вызовах из разных корутин.
export
class connection : public db::query_ops<connection> {
public:
  /// @brief Асинхронно открывает соединение с SQLite и применяет настройки PRAGMA.
  /// @param config Параметры подключения к базе данных.
  /// @return Открытое соединение `connection`.
  /// @throws conserv::db::database_error При ошибке открытия файла БД или выполнения PRAGMA.
  static awaitable<connection> open(connection_config config = {});

public:
  connection(const connection&) = delete;
  connection& operator=(const connection&) = delete;

  connection(connection&&) noexcept = default;
  connection& operator=(connection&&) noexcept = default;

  /// @brief Закрывает дескриптор БД (выгружая закрытие в пул потоков при разрушении последнего владельца).
  ~connection();

  /// @brief Начинает новую транзакцию (`BEGIN DEFERRED` или `BEGIN IMMEDIATE` для транзакций с записью).
  /// @param immediate Если `true`, захватывает блокировку записи сразу при старте транзакции (`BEGIN IMMEDIATE`).
  /// @return RAII-объект `transaction`.
  awaitable<transaction> begin(bool immediate = false);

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


} // namespace conserv::db::sqlite
