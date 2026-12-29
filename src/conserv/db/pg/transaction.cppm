export module conserv.db.pg:transaction;

import std;
import conserv;
import conserv.db;
import :connection;


namespace conserv::db::pg {


/// @brief RAII-обёртка активной транзакции PostgreSQL.
///
/// Удерживает эксклюзивный доступ к соединению на всё время жизни транзакции.
/// Поддерживает весь набор операций `db::query_ops` (`execute`, `query`, `query_as`, `stream`, `stream_as`).
/// Если объект разрушается без явного вызова `commit()` или `rollback()`, деструктор
/// помечает соединение как требующее сброса/закрытия, не допуская утечки открытой транзакции в пул.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
export
class transaction : public db::query_ops<transaction> {
public:
  transaction(const transaction&) = delete;
  transaction& operator=(const transaction&) = delete;

  transaction(transaction&&) noexcept = default;
  transaction& operator=(transaction&&) noexcept = default;

  /// @brief Помечает незавершённую транзакцию как прерванную при разрушении без `commit()`/`rollback()`.
  ~transaction();

  /// @brief Фиксирует транзакцию (`COMMIT`) и освобождает соединение.
  /// @throws conserv::logic_error Если транзакция уже была завершена ранее.
  awaitable<void> commit();

  /// @brief Явно откатывает транзакцию (`ROLLBACK`) и освобождает соединение.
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


} // namespace conserv::db::pg
