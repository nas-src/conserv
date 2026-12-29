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


void throw_if_sqlite_error(int rc, sqlite3* db, std::string_view context) {
  if (rc == SQLITE_OK || rc == SQLITE_ROW || rc == SQLITE_DONE) {
    return;
  }

  const char* msg = db ? sqlite3_errmsg(db) : sqlite3_errstr(rc);
  const std::string text = std::format("{}: {}", context, msg ? msg : "unknown sqlite error");

  const int primary_code = rc & 0xFF;
  if (primary_code == SQLITE_CONSTRAINT) {
    throw db::constraint_error(text);
  }
  throw db::database_error(text);
}


void bind_parameters(sqlite3* db, sqlite3_stmt* stmt, const std::vector<db::value>& params) {
  for (std::size_t i = 0; i < params.size(); ++i) {
    const int idx = static_cast<int>(i + 1);
    const int rc = std::visit([&](const auto& val) -> int {
      using T = std::decay_t<decltype(val)>;
      if constexpr (std::same_as<T, std::nullptr_t>) {
        return sqlite3_bind_null(stmt, idx);
      } else if constexpr (std::same_as<T, bool>) {
        return sqlite3_bind_int64(stmt, idx, val ? 1 : 0);
      } else if constexpr (std::same_as<T, std::int64_t>) {
        return sqlite3_bind_int64(stmt, idx, val);
      } else if constexpr (std::same_as<T, double>) {
        return sqlite3_bind_double(stmt, idx, val);
      } else if constexpr (std::same_as<T, std::string>) {
        return sqlite3_bind_text64(
          stmt,
          idx,
          val.data(),
          static_cast<sqlite3_uint64>(val.size()),
          SQLITE_TRANSIENT,
          SQLITE_UTF8
        );
      } else if constexpr (std::same_as<T, std::vector<std::byte>>) {
        const void* ptr = val.empty() ? static_cast<const void*>("") : static_cast<const void*>(val.data());
        return sqlite3_bind_blob64(
          stmt,
          idx,
          ptr,
          static_cast<sqlite3_uint64>(val.size()),
          SQLITE_TRANSIENT
        );
      } else if constexpr (std::same_as<T, conserv::uuid>) {
        const auto sp = val.as_bytes();
        return sqlite3_bind_blob64(
          stmt,
          idx,
          sp.data(),
          static_cast<sqlite3_uint64>(sp.size()),
          SQLITE_TRANSIENT
        );
      } else if constexpr (std::same_as<T, std::chrono::system_clock::time_point>) {
        using namespace std::chrono;
        const auto us = duration_cast<microseconds>(val.time_since_epoch()).count();
        return sqlite3_bind_int64(stmt, idx, static_cast<sqlite3_int64>(us));
      } else if constexpr (std::same_as<T, std::chrono::year_month_day>) {
        const auto text = std::format("{:%F}", val);
        return sqlite3_bind_text64(
          stmt,
          idx,
          text.data(),
          static_cast<sqlite3_uint64>(text.size()),
          SQLITE_TRANSIENT,
          SQLITE_UTF8
        );
      } else if constexpr (std::same_as<T, std::any>) {
        throw db::value_error("driver-specific std::any parameter is not supported by SQLite");
      }
    }, params[i]);

    throw_if_sqlite_error(rc, db, "sqlite3_bind failed");
  }
}


db::value extract_column_value(sqlite3_stmt* stmt, int col) {
  switch (sqlite3_column_type(stmt, col)) {
    case SQLITE_NULL:
      return nullptr;
    case SQLITE_INTEGER:
      return static_cast<std::int64_t>(sqlite3_column_int64(stmt, col));
    case SQLITE_FLOAT:
      return sqlite3_column_double(stmt, col);
    case SQLITE_TEXT: {
      const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, col));
      const int bytes = sqlite3_column_bytes(stmt, col);
      return text ? std::string(text, static_cast<std::size_t>(bytes)) : std::string{};
    }
    case SQLITE_BLOB: {
      const auto* blob = static_cast<const std::byte*>(sqlite3_column_blob(stmt, col));
      const int bytes = sqlite3_column_bytes(stmt, col);
      if (!blob || bytes <= 0) {
        return std::vector<std::byte>{};
      }
      return std::vector<std::byte>(blob, blob + bytes);
    }
    default:
      return nullptr;
  }
}


} // namespace


awaitable<connection> connection::open(connection_config config) {
  auto state = std::make_shared<detail::connection_impl>();
  state->executor = config.executor ? config.executor : &thread_pool_executor::global();

  co_await state->executor->submit([state, cfg = std::move(config)]() {
    const int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_URI | SQLITE_OPEN_NOMUTEX;
    sqlite3* raw_db = nullptr;
    const int rc = sqlite3_open_v2(cfg.path.c_str(), &raw_db, flags, nullptr);
    state->db = raw_db;
    throw_if_sqlite_error(rc, raw_db, "sqlite3_open_v2 failed");

    if (cfg.busy_timeout > std::chrono::milliseconds::zero()) {
      sqlite3_busy_timeout(raw_db, static_cast<int>(cfg.busy_timeout.count()));
    }

    if (cfg.foreign_keys) {
      char* err = nullptr;
      const int fk_rc = sqlite3_exec(raw_db, "PRAGMA foreign_keys = ON;", nullptr, nullptr, &err);
      if (fk_rc != SQLITE_OK) {
        std::string msg = err ? err : "failed to enable foreign_keys";
        sqlite3_free(err);
        throw db::database_error(msg);
      }
    }

    if (cfg.enable_wal && cfg.path != ":memory:") {
      char* err = nullptr;
      const int wal_rc = sqlite3_exec(raw_db, "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL;", nullptr, nullptr, &err);
      if (wal_rc != SQLITE_OK) {
        std::string msg = err ? err : "failed to enable WAL mode";
        sqlite3_free(err);
        throw db::database_error(msg);
      }
    }
  });

  co_return connection(std::move(state));
}


connection::connection(std::shared_ptr<detail::connection_impl> impl) noexcept
  : impl_(std::move(impl)) {
}


connection::~connection() {
  if (!impl_) {
    return;
  }
  if (impl_.use_count() == 1 && impl_->db != nullptr && impl_->executor != nullptr) {
    auto closing = std::move(impl_);
    closing->executor->post([closing]() mutable {
      closing.reset();
    });
  }
}


awaitable<transaction> connection::begin(bool immediate) {
  if (!impl_) {
    throw logic_error("cannot begin transaction on a moved-from sqlite::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();
  co_await execute_unlocked(immediate ? "BEGIN IMMEDIATE;" : "BEGIN DEFERRED;", {});
  co_return transaction(impl_, std::move(guard));
}


awaitable<std::uint64_t> connection::execute_raw(std::string_view sql, std::vector<db::value> params) {
  if (!impl_) {
    throw logic_error("cannot execute query on a moved-from sqlite::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();
  co_return co_await execute_unlocked(sql, std::move(params));
}


awaitable<std::vector<db::row>> connection::query_raw(std::string_view sql, std::vector<db::value> params) {
  if (!impl_) {
    throw logic_error("cannot query on a moved-from sqlite::connection");
  }
  auto guard = co_await impl_->access_gate.acquire_scoped();
  co_return co_await query_unlocked(sql, std::move(params));
}


generator<db::row> connection::stream_raw(std::string sql, std::vector<db::value> params) {
  if (!impl_) {
    throw logic_error("cannot stream on a moved-from sqlite::connection");
  }

  auto guard = co_await impl_->access_gate.acquire_scoped();
  auto gen = stream_unlocked(std::move(sql), std::move(params));
  while (auto r = co_await gen.next()) {
    co_yield std::move(*r);
  }
}


awaitable<std::uint64_t> connection::execute_unlocked(std::string_view sql, std::vector<db::value> params) {
  auto state = impl_;
  std::string sql_copy(sql);

  co_return co_await state->executor->submit(
    [state, sql_str = std::move(sql_copy), bound = std::move(params)]() -> std::uint64_t {
      sqlite3_stmt* raw_stmt = nullptr;
      const int prep_rc = sqlite3_prepare_v2(
        state->db,
        sql_str.data(),
        static_cast<int>(sql_str.size()),
        &raw_stmt,
        nullptr
      );
      throw_if_sqlite_error(prep_rc, state->db, "sqlite3_prepare_v2 failed");

      scope_exit finalize_stmt([raw_stmt] noexcept {
        sqlite3_finalize(raw_stmt);
      });

      bind_parameters(state->db, raw_stmt, bound);

      const int step_rc = sqlite3_step(raw_stmt);
      throw_if_sqlite_error(step_rc, state->db, "sqlite3_step failed");

      return static_cast<std::uint64_t>(sqlite3_changes64(state->db));
    }
  );
}


awaitable<std::vector<db::row>> connection::query_unlocked(std::string_view sql, std::vector<db::value> params) {
  auto state = impl_;
  std::string sql_copy(sql);

  co_return co_await state->executor->submit(
    [state, sql_str = std::move(sql_copy), bound = std::move(params)]() -> std::vector<db::row> {
      sqlite3_stmt* raw_stmt = nullptr;
      const int prep_rc = sqlite3_prepare_v2(
        state->db,
        sql_str.data(),
        static_cast<int>(sql_str.size()),
        &raw_stmt,
        nullptr
      );
      throw_if_sqlite_error(prep_rc, state->db, "sqlite3_prepare_v2 failed");

      scope_exit finalize_stmt([raw_stmt] noexcept {
        sqlite3_finalize(raw_stmt);
      });

      bind_parameters(state->db, raw_stmt, bound);

      const int col_count = sqlite3_column_count(raw_stmt);
      auto names = std::make_shared<std::vector<std::string>>();
      names->reserve(static_cast<std::size_t>(col_count));
      for (int c = 0; c < col_count; ++c) {
        const char* name = sqlite3_column_name(raw_stmt, c);
        names->emplace_back(name ? name : "");
      }

      std::vector<db::row> rows;
      while (true) {
        const int rc = sqlite3_step(raw_stmt);
        if (rc == SQLITE_DONE) {
          break;
        }
        throw_if_sqlite_error(rc, state->db, "sqlite3_step failed");

        std::vector<db::value> vals;
        vals.reserve(static_cast<std::size_t>(col_count));
        for (int c = 0; c < col_count; ++c) {
          vals.push_back(extract_column_value(raw_stmt, c));
        }
        rows.emplace_back(names, std::move(vals));
      }

      return rows;
    }
  );
}


generator<db::row> connection::stream_unlocked(std::string sql, std::vector<db::value> params) {
  auto state = impl_;

  struct stmt_holder {
    std::shared_ptr<detail::connection_impl> state;
    sqlite3_stmt*                            stmt = nullptr;

    ~stmt_holder() {
      if (stmt != nullptr && state && state->executor) {
        sqlite3_stmt* s = stmt;
        auto st = state;
        st->executor->post([st, s]() {
          sqlite3_finalize(s);
        });
      }
    }
  };

  auto holder = std::make_shared<stmt_holder>();
  holder->state = state;

  auto col_names = co_await state->executor->submit(
    [state, holder, sql_str = std::move(sql), bound = std::move(params)]() {
      sqlite3_stmt* raw_stmt = nullptr;
      const int prep_rc = sqlite3_prepare_v2(
        state->db,
        sql_str.data(),
        static_cast<int>(sql_str.size()),
        &raw_stmt,
        nullptr
      );
      throw_if_sqlite_error(prep_rc, state->db, "sqlite3_prepare_v2 failed");
      holder->stmt = raw_stmt;

      bind_parameters(state->db, raw_stmt, bound);

      const int col_count = sqlite3_column_count(raw_stmt);
      auto names = std::make_shared<std::vector<std::string>>();
      names->reserve(static_cast<std::size_t>(col_count));
      for (int c = 0; c < col_count; ++c) {
        const char* name = sqlite3_column_name(raw_stmt, c);
        names->emplace_back(name ? name : "");
      }
      return names;
    }
  );

  constexpr std::size_t batch_size = 64;
  while (true) {
    auto batch = co_await state->executor->submit([state, holder, col_names]() -> std::vector<db::row> {
      std::vector<db::row> chunk;
      chunk.reserve(batch_size);
      const int col_count = static_cast<int>(col_names->size());

      for (std::size_t i = 0; i < batch_size; ++i) {
        const int rc = sqlite3_step(holder->stmt);
        if (rc == SQLITE_DONE) {
          sqlite3_finalize(holder->stmt);
          holder->stmt = nullptr;
          break;
        }
        throw_if_sqlite_error(rc, state->db, "sqlite3_step failed");

        std::vector<db::value> vals;
        vals.reserve(static_cast<std::size_t>(col_count));
        for (int c = 0; c < col_count; ++c) {
          vals.push_back(extract_column_value(holder->stmt, c));
        }
        chunk.emplace_back(col_names, std::move(vals));
      }
      return chunk;
    });

    if (batch.empty()) {
      break;
    }

    for (auto& r : batch) {
      co_yield std::move(r);
    }

    if (holder->stmt == nullptr) {
      break;
    }
  }
}


} // namespace conserv::db::sqlite