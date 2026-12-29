#include <gtest/gtest.h>

import std;
import conserv;
import conserv.db;
import conserv.db.sqlite;

using conserv::awaitable;
using conserv::event_loop;
using conserv::uuid;
using conserv::db::constraint_error;
using conserv::db::database_error;
using conserv::db::sqlite::connection;
using conserv::db::sqlite::connection_config;
using conserv::db::sqlite::pool;
using conserv::db::sqlite::pool_config;


namespace {


template <typename T>
T run_sync(awaitable<T> coro) {
  event_loop loop;
  std::optional<T> result;
  std::exception_ptr err;

  auto tsk = [&]() -> conserv::task {
    try {
      result.emplace(co_await std::move(coro));
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };

  loop.spawn(tsk());
  loop.run();

  if (err) {
    std::rethrow_exception(err);
  }
  return std::move(*result);
}


void run_sync(awaitable<void> coro) {
  event_loop loop;
  std::exception_ptr err;

  auto tsk = [&]() -> conserv::task {
    try {
      co_await std::move(coro);
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };

  loop.spawn(tsk());
  loop.run();
  if (err) {
    std::rethrow_exception(err);
  }
}


struct user_record {
  uuid                                  id;
  std::string                           email;
  bool                                  active;
  std::optional<std::string>            bio;
  std::chrono::system_clock::time_point created_at;
};


struct item_record {
  std::int64_t id;
  std::string  title;
};


conserv::task spawn_pool_worker(pool& p, std::atomic<int>& counter, int id) {
  auto c = co_await p.acquire();
  co_await c.execute("INSERT INTO log (msg) VALUES (?1);", std::format("msg-{}", id));
  counter.fetch_add(1);
}


} // namespace


template <>
struct conserv::db::from_row<user_record> {
  static user_record map(const conserv::db::row& r) {
    return user_record{
      .id = r.get<uuid>("id"),
      .email = r.get<std::string>("email"),
      .active = r.get<bool>("active"),
      .bio = r.get<std::optional<std::string>>("bio"),
      .created_at = r.get<std::chrono::system_clock::time_point>("created_at"),
    };
  }
};


template <>
struct conserv::db::from_row<item_record> {
  static item_record map(const conserv::db::row& r) {
    return item_record{
      .id = r.get<std::int64_t>("id"),
      .title = r.get<std::string>("title"),
    };
  }
};


TEST(sqlite_test, execute_query_and_aggregate_mapping_with_uuid_and_timestamps) {
  run_sync([]() -> awaitable<void> {
    auto db = co_await connection::open({.path = ":memory:"});

    co_await db.execute(R"(
      CREATE TABLE users (
        id BLOB PRIMARY KEY,
        email TEXT NOT NULL UNIQUE,
        active INTEGER NOT NULL,
        bio TEXT,
        created_at INTEGER NOT NULL
      );
    )");

    const uuid id1 = uuid::v7();
    const uuid id2 = uuid::v7();
    const auto now = std::chrono::time_point_cast<std::chrono::microseconds>(
      std::chrono::system_clock::now()
    );

    const auto inserted1 = co_await db.execute(
      "INSERT INTO users (id, email, active, bio, created_at) VALUES (?1, ?2, ?3, ?4, ?5);",
      id1, "alice@example.com", true, std::optional<std::string>{"Backend dev"}, now
    );
    EXPECT_EQ(inserted1, 1u);

    const auto inserted2 = co_await db.execute(
      "INSERT INTO users (id, email, active, bio, created_at) VALUES (?1, ?2, ?3, ?4, ?5);",
      id2, "bob@example.com", false, std::nullopt, now
    );
    EXPECT_EQ(inserted2, 1u);

    const auto users = co_await db.query_as<user_record>(
      "SELECT id, email, active, bio, created_at FROM users ORDER BY email ASC;"
    );

    EXPECT_EQ(users.size(), 2u);
    if (users.size() == 2u) {
      EXPECT_EQ(users[0].id, id1);
      EXPECT_EQ(users[0].email, "alice@example.com");
      EXPECT_TRUE(users[0].active);
      EXPECT_EQ(users[0].bio, std::optional<std::string>{"Backend dev"});
      EXPECT_EQ(users[0].created_at, now);

      EXPECT_EQ(users[1].id, id2);
      EXPECT_EQ(users[1].email, "bob@example.com");
      EXPECT_FALSE(users[1].active);
      EXPECT_FALSE(users[1].bio.has_value());
    }

    const auto found = co_await db.query_one_as<user_record>(
      "SELECT id, email, active, bio, created_at FROM users WHERE id = ?1;",
      id2
    );
    EXPECT_TRUE(found.has_value());
    if (found.has_value()) {
      EXPECT_EQ(found->email, "bob@example.com");
    }

    const auto missing = co_await db.query_one_as<user_record>(
      "SELECT id, email, active, bio, created_at FROM users WHERE id = ?1;",
      uuid::v4()
    );
    EXPECT_FALSE(missing.has_value());
  }());
}


TEST(sqlite_test, throws_constraint_error_on_unique_or_foreign_key_violation) {
  run_sync([]() -> awaitable<void> {
    auto db = co_await connection::open({.path = ":memory:"});

    co_await db.execute("CREATE TABLE tags (id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE);");
    co_await db.execute("INSERT INTO tags (name) VALUES (?1);", "cpp23");

    EXPECT_THROW(
      co_await db.execute("INSERT INTO tags (name) VALUES (?1);", "cpp23"),
      constraint_error
    );

    EXPECT_THROW(
      co_await db.execute("SELECT * FROM non_existent_table;"),
      database_error
    );
  }());
}


TEST(sqlite_test, transaction_commits_and_rolls_back_automatically_on_drop) {
  run_sync([]() -> awaitable<void> {
    auto db = co_await connection::open({.path = ":memory:"});
    co_await db.execute("CREATE TABLE items (id INTEGER PRIMARY KEY, title TEXT NOT NULL);");

    // 1. Успешный commit
    {
      auto tx = co_await db.begin(true);
      co_await tx.execute("INSERT INTO items (id, title) VALUES (?1, ?2);", 1, "committed");
      co_await tx.commit();
    }

    // 2. Явный rollback
    {
      auto tx = co_await db.begin(true);
      co_await tx.execute("INSERT INTO items (id, title) VALUES (?1, ?2);", 2, "explicit_rollback");
      co_await tx.rollback();
    }

    // 3. Автоматический rollback при разрушении без commit()
    {
      auto tx = co_await db.begin(true);
      co_await tx.execute("INSERT INTO items (id, title) VALUES (?1, ?2);", 3, "auto_rollback");
    }

    const auto items = co_await db.query_as<item_record>("SELECT id, title FROM items ORDER BY id;");
    EXPECT_EQ(items.size(), 1u);
    if (items.size() == 1u) {
      EXPECT_EQ(items[0].id, 1);
      EXPECT_EQ(items[0].title, "committed");
    }
  }());
}


TEST(sqlite_test, streams_large_result_sets_across_multiple_batches) {
  run_sync([]() -> awaitable<void> {
    auto db = co_await connection::open({.path = ":memory:"});
    co_await db.execute("CREATE TABLE numbers (val INTEGER NOT NULL);");

    constexpr int total_rows = 250;
    {
      auto tx = co_await db.begin(true);
      for (int i = 1; i <= total_rows; ++i) {
        co_await tx.execute("INSERT INTO numbers (val) VALUES (?1);", i);
      }
      co_await tx.commit();
    }

    std::int64_t sum = 0;
    int count = 0;
    auto gen = db.stream("SELECT val FROM numbers ORDER BY val ASC;");
    while (auto r = co_await gen.next()) {
      sum += r->get<std::int64_t>(0);
      ++count;
    }

    EXPECT_EQ(count, total_rows);
    EXPECT_EQ(sum, static_cast<std::int64_t>(total_rows) * (total_rows + 1) / 2);
  }());
}


TEST(sqlite_test, connection_pool_shares_memory_db_and_works_with_file_wal) {
  // 1. Проверка пула на :memory:
  run_sync([]() -> awaitable<void> {
    pool db_pool({
      .connection = {.path = ":memory:"},
      .max_connections = 4,
    });

    {
      auto conn = co_await db_pool.acquire();
      co_await conn.execute("CREATE TABLE kv (k TEXT PRIMARY KEY, v TEXT NOT NULL);");
      co_await conn.execute("INSERT INTO kv (k, v) VALUES (?1, ?2);", "lang", "c++23");
    }

    {
      auto conn = co_await db_pool.acquire();
      auto row = co_await conn.query_one("SELECT v FROM kv WHERE k = ?1;", "lang");
      EXPECT_TRUE(row.has_value());
      if (row.has_value()) {
        EXPECT_EQ(row->get<std::string>(0), "c++23");
      }
    }
  }());

  // 2. Проверка пула на временном файле в режиме WAL
  const auto tmp_path = std::filesystem::temp_directory_path() /
    std::format("conserv_sqlite_test_{}.db", uuid::v4());

  struct file_cleanup {
    std::filesystem::path base;
    ~file_cleanup() {
      std::error_code ec;
      std::filesystem::remove(base, ec);
      std::filesystem::remove(base.string() + "-wal", ec);
      std::filesystem::remove(base.string() + "-shm", ec);
    }
  } cleanup{tmp_path};

  run_sync([&]() -> awaitable<void> {
    pool file_pool({
      .connection = {.path = tmp_path.string(), .enable_wal = true},
      .max_connections = 3,
    });

    {
      auto c = co_await file_pool.acquire();
      co_await c.execute("CREATE TABLE log (msg TEXT NOT NULL);");
    }

    auto& loop = event_loop::current();
    std::atomic<int> done{0};
    for (int id = 1; id <= 3; ++id) {
      loop.spawn(spawn_pool_worker(file_pool, done, id));
    }

    while (done.load() < 3) {
      co_await conserv::sleep(std::chrono::milliseconds{2});
    }

    auto c = co_await file_pool.acquire();
    const auto rows = co_await c.query("SELECT msg FROM log;");
    EXPECT_EQ(rows.size(), 3u);
  }());
}
