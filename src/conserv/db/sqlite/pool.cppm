export module conserv.db.sqlite:pool;

import std;
import conserv;
import conserv.db;
import :connection;
import :transaction;


namespace conserv::db::sqlite {


/// @brief Конфигурация асинхронного пула соединений SQLite.
export
struct pool_config {
  /// @brief Параметры открытия каждого соединения в пуле.
  connection_config connection{};

  /// @brief Максимальное количество одновременно открытых соединений в пуле.
  /// @note Для баз данных в памяти (`":memory:"`) пул автоматически использует ровно 1 общее соединение,
  ///       чтобы все корутины работали с одним и тем же экземпляром in-memory БД.
  std::size_t max_connections = 4;
};


export
class pool;


/// @brief RAII-аренда соединения из `sqlite::pool`.
///
/// Предоставляет прозрачный доступ к методам `connection` и `db::query_ops`
/// и автоматически возвращает соединение в список свободных соединений пула при разрушении.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
export
class pooled_connection : public db::query_ops<pooled_connection> {
public:
  pooled_connection(const pooled_connection&) = delete;
  pooled_connection& operator=(const pooled_connection&) = delete;

  pooled_connection(pooled_connection&&) noexcept = default;
  pooled_connection& operator=(pooled_connection&&) noexcept = default;

  /// @brief Возвращает арендованное соединение обратно в пул и освобождает слот семафора.
  ~pooled_connection();

  /// @brief Возвращает ссылку на базовое соединение `sqlite::connection`.
  connection& operator*() noexcept;

  /// @brief Возвращает константную ссылку на базовое соединение `sqlite::connection`.
  const connection& operator*() const noexcept;

  /// @brief Предоставляет доступ к методам базового соединения `sqlite::connection`.
  connection* operator->() noexcept;

  /// @brief Предоставляет константный доступ к методам базового соединения `sqlite::connection`.
  const connection* operator->() const noexcept;

  /// @brief Начинает новую транзакцию на арендованном соединении.
  awaitable<transaction> begin(bool immediate = false);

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


/// @brief Асинхронный пул соединений SQLite для многопоточных серверов и интеграции с `conserv.ioc`.
export
class pool {
public:
  /// @brief Создаёт пул соединений SQLite с указанной конфигурацией.
  /// @param config Параметры пула и соединений.
  explicit pool(pool_config config = {});

  pool(const pool&) = delete;
  pool& operator=(const pool&) = delete;

  pool(pool&&) noexcept = default;
  pool& operator=(pool&&) noexcept = default;

  /// @brief Асинхронно получает свободное соединение из пула (создавая новое при необходимости).
  /// @return RAII-обёртка `pooled_connection`, возвращающая соединение в пул при разрушении.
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


inline awaitable<transaction> pooled_connection::begin(bool immediate) {
  return conn_->begin(immediate);
}


inline awaitable<std::uint64_t> pooled_connection::execute_raw(std::string_view sql, std::vector<db::value> params) {
  return conn_->execute_raw(sql, std::move(params));
}


inline awaitable<std::vector<db::row>> pooled_connection::query_raw(std::string_view sql, std::vector<db::value> params) {
  return conn_->query_raw(sql, std::move(params));
}


inline generator<db::row*> pooled_connection::stream_raw(std::string sql, std::vector<db::value> params) {
  return conn_->stream_raw(std::move(sql), std::move(params));
}


} // namespace conserv::db::sqlite
