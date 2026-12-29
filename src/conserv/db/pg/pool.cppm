export module conserv.db.pg:pool;

import std;
import conserv;
import conserv.db;
import :connection;
import :transaction;


namespace conserv::db::pg {


/// @brief Конфигурация асинхронного пула соединений PostgreSQL.
export
struct pool_config {
  /// @brief Параметры подключения к серверу PostgreSQL.
  connection_config connection{};

  /// @brief Максимальное количество одновременно открытых соединений в пуле.
  std::size_t max_connections = 8;
};


export
class pool;


/// @brief RAII-аренда соединения из `pg::pool`.
///
/// Автоматически возвращает исправное соединение обратно в пул при разрушении
/// (если соединение было повреждено или осталось в незакрытой транзакции, оно закрывается).
export
class pooled_connection : public db::query_ops<pooled_connection> {
public:
  pooled_connection(const pooled_connection&) = delete;
  pooled_connection& operator=(const pooled_connection&) = delete;

  pooled_connection(pooled_connection&&) noexcept = default;
  pooled_connection& operator=(pooled_connection&&) noexcept = default;

  /// @brief Возвращает исправное соединение обратно в пул и освобождает слот семафора.
  ~pooled_connection();

  connection& operator*() noexcept;
  const connection& operator*() const noexcept;

  connection* operator->() noexcept;
  const connection* operator->() const noexcept;

  /// @brief Начинает новую транзакцию на арендованном соединении.
  awaitable<transaction> begin(
    isolation_level level = isolation_level::read_committed,
    bool read_only = false
  );

private:
  friend class pool;
  friend class db::query_ops<pooled_connection>;
  struct state;

  pooled_connection(std::shared_ptr<state> pool_state, connection conn, semaphore_guard guard) noexcept;

  awaitable<std::uint64_t> execute_raw(std::string_view sql, std::vector<db::value> params);
  awaitable<std::vector<db::row>> query_raw(std::string_view sql, std::vector<db::value> params);
  generator<db::row*> stream_raw(std::string sql, std::vector<db::value> params);

private:
  std::shared_ptr<state>         pool_state_;
  std::optional<connection>      conn_;
  std::optional<semaphore_guard> guard_;
};


/// @brief Асинхронный пул соединений PostgreSQL для многопоточных серверов и интеграции с `conserv.ioc`.
export
class pool {
public:
  explicit pool(pool_config config = {});

  pool(const pool&) = delete;
  pool& operator=(const pool&) = delete;

  pool(pool&&) noexcept = default;
  pool& operator=(pool&&) noexcept = default;

  /// @brief Асинхронно получает исправное соединение из пула (создавая новое при необходимости).
  awaitable<pooled_connection> acquire();

private:
  friend class pooled_connection;
  using state = pooled_connection::state;

  std::shared_ptr<state> state_;
};


inline connection& pooled_connection::operator*() noexcept {
  return *conn_;
}


inline const connection& pooled_connection::operator*() const noexcept {
  return *conn_;
}


inline connection* pooled_connection::operator->() noexcept {
  return std::addressof(*conn_);
}


inline const connection* pooled_connection::operator->() const noexcept {
  return std::addressof(*conn_);
}


inline awaitable<transaction> pooled_connection::begin(isolation_level level, bool read_only) {
  return conn_->begin(level, read_only);
}


} // namespace conserv::db::pg
