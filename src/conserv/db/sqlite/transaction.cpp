module;

#include <sqlite3.h>

module conserv.db.sqlite;

import std;
import conserv;
import conserv.db;
import :connection;
import :connection_impl;
import :transaction;


namespace conserv::db::sqlite {
namespace {


void schedule_rollback(
  std::shared_ptr<detail::connection_impl> state,
  std::optional<semaphore_guard> guard
) {
  if (!state || !state->db || !state->executor) {
    return;
  }

  state->executor->post([s = std::move(state), g = std::move(guard)]() mutable {
    sqlite3_exec(s->db, "ROLLBACK;", nullptr, nullptr, nullptr);
  });
}


} // namespace


transaction::transaction(
  std::shared_ptr<detail::connection_impl> conn_impl,
  semaphore_guard lock
) noexcept
  : conn_impl_(std::move(conn_impl))
  , conn_(connection(conn_impl_))
  , lock_(std::move(lock)) {
}


transaction::~transaction() {
  if (!finished_ && conn_impl_ && conn_impl_->db && conn_impl_->executor) {
    finished_ = true;
    schedule_rollback(std::move(conn_impl_), std::move(lock_));
  }
}


awaitable<void> transaction::commit() {
  ensure_active();
  finished_ = true;

  std::exception_ptr error;
  try {
    co_await conn_->execute_unlocked("COMMIT;", {});
  } catch (...) {
    error = std::current_exception();
  }

  if (error) {
    schedule_rollback(std::move(conn_impl_), std::move(lock_));
    conn_.reset();
    std::rethrow_exception(error);
  }

  lock_.reset();
  conn_.reset();
  conn_impl_.reset();
}


awaitable<void> transaction::rollback() {
  ensure_active();
  finished_ = true;

  std::exception_ptr error;
  try {
    co_await conn_->execute_unlocked("ROLLBACK;", {});
  } catch (...) {
    error = std::current_exception();
  }

  if (error) {
    schedule_rollback(std::move(conn_impl_), std::move(lock_));
    conn_.reset();
    std::rethrow_exception(error);
  }

  lock_.reset();
  conn_.reset();
  conn_impl_.reset();
}


void transaction::ensure_active() const {
  if (finished_ || !conn_) {
    throw logic_error("sqlite::transaction has already been committed or rolled back");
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


} // namespace conserv::db::sqlite