export module conserv.db.sqlite:transaction;

import std;
import conserv;
import conserv.db;
import :connection;


namespace conserv::db::sqlite {


/// @brief RAII-обёртка активной транзакции SQLite.
///
/// Удерживает эксклюзивный доступ к соединению на всё время жизни транзакции.
/// Поддерживает весь набор операций `db::query_ops` (`execute`, `query`, `query_as`, `stream`, `stream_as`).
/// Если объект разрушается без явного вызова `commit()` или `rollback()` (например,
/// при выходе из области видимости по исключению), деструктор автоматически ставит
/// выполнение `ROLLBACK` в очередь `thread_pool_executor`.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
export
class transaction : public db::query_ops<transaction> {
public:
  transaction(const transaction&) = delete;
  transaction& operator=(const transaction&) = delete;

  transaction(transaction&&) noexcept = default;
  transaction& operator=(transaction&&) noexcept = default;

  /// @brief Автоматически откатывает незавершённую транзакцию (`ROLLBACK`) и освобождает соединение.
  ~transaction();

  /// @brief Фиксирует изменения транзакции (`COMMIT`) и освобождает соединение.
  /// @throws conserv::logic_error Если транзакция уже была завершена ранее.
  awaitable<void> commit();

  /// @brief Явно откатывает изменения транзакции (`ROLLBACK`) и освобождает соединение.
  /// @throws conserv::logic_error Если транзакция уже была завершена ранее.
  awaitable<void> rollback();

private:
  friend class connection;
  friend class db::query_ops<transaction>;

  transaction(std::shared_ptr<detail::connection_impl> conn_impl, semaphore_guard lock) noexcept;
  void ensure_active() const;

  awaitable<std::uint64_t> execute_raw(std::string_view sql, std::vector<db::value> params);
  awaitable<std::vector<db::row>> query_raw(std::string_view sql, std::vector<db::value> params);
  generator<db::row*> stream_raw(std::string sql, std::vector<db::value> params);

private:
  std::shared_ptr<detail::connection_impl> conn_impl_;
  std::optional<connection>                conn_;
  std::optional<semaphore_guard>           lock_;
  bool                                     finished_ = false;
};

} // namespace conserv::db::sqlite
