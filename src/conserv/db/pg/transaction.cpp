module conserv.db.pg;

import std;
import conserv;
import conserv.db;
import :connection;
import :connection_impl;
import :transaction;


namespace conserv::db::pg {


transaction::transaction(std::shared_ptr<detail::connection_impl> conn_impl, semaphore_guard lock) noexcept
  : conn_impl_(std::move(conn_impl))
  , conn_(connection(conn_impl_))
  , lock_(std::move(lock)) {
}


transaction::~transaction() {
  if (!finished_ && conn_impl_) {
    // Если транзакция разрушена без commit() или rollback() (например, при исключении),
    // помечаем соединение как broken — пул не вернёт его в idle и закроет сокет (сервер сам откатит транзакцию).
    conn_impl_->broken = true;
  }
}


void transaction::ensure_active() const {
  if (finished_ || !conn_) {
    throw logic_error("pg::transaction has already been committed or rolled back");
  }
}


awaitable<std::uint64_t> transaction::execute_raw(std::string_view sql, std::vector<db::value> params) {
  ensure_active();
  return conn_->execute_unlocked(sql, std::move(params));
}


awaitable<std::vector<db::row>> transaction::query_raw(std::string_view sql, std::vector<db::value> params) {
  ensure_active();
  return conn_->query_unlocked(sql, std::move(params));
}


generator<db::row*> transaction::stream_raw(std::string sql, std::vector<db::value> params) {
  ensure_active();
  auto gen = conn_->stream_unlocked(std::move(sql), std::move(params));
  while (auto* r = co_await gen.next()) {
    co_yield r;
  }
}


awaitable<void> transaction::commit() {
  ensure_active();
  finished_ = true;
  try {
    co_await conn_->execute_unlocked("COMMIT", {});
  } catch (...) {
    if (conn_impl_) {
      conn_impl_->broken = true;
    }
    throw;
  }

  lock_.reset();
  conn_.reset();
  conn_impl_.reset();
}


awaitable<void> transaction::rollback() {
  ensure_active();
  finished_ = true;
  try {
    co_await conn_->execute_unlocked("ROLLBACK", {});
  } catch (...) {
    if (conn_impl_) {
      conn_impl_->broken = true;
    }
    throw;
  }

  lock_.reset();
  conn_.reset();
  conn_impl_.reset();
}


} // namespace conserv::db::pg