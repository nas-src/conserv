#include <gtest/gtest.h>

import std;
import conserv;
import conserv.codec;
import conserv.db;
import conserv.db.pg;

using conserv::awaitable;
using conserv::event_loop;
using conserv::uuid;
using conserv::db::constraint_error;
using conserv::db::database_error;
using conserv::db::pg::bound_type;
using conserv::db::pg::connection;
using conserv::db::pg::connection_config;
using conserv::db::pg::date_range;
using conserv::db::pg::int8_array;
using conserv::db::pg::int8_range;
using conserv::db::pg::isolation_level;
using conserv::db::pg::pool;
using conserv::db::pg::pool_config;
using conserv::db::pg::range_bound;
using conserv::db::pg::text_array;
using conserv::db::pg::tstz_range;
using conserv::db::pg::uuid_array;


namespace {


connection_config make_pg_config() {
  return connection_config{
    .host = "172.18.10.173",
    .port = 15432,
    .user = "user",
    .password = "123",
    .database = "gasls-nsi-storage",
    .application_name = "conserv_pg_test",
    .connect_timeout = std::chrono::seconds{3},
  };
}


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


enum class user_role {
  guest,
  user,
  admin,
};


struct test_record {
  uuid                                  id;
  std::string                           email;
  user_role                             role;
  bool                                  is_active;
  std::int64_t                          score;
  double                                rating;
  std::optional<std::vector<std::byte>> payload;
  std::optional<std::string>            bio;
  std::chrono::year_month_day           birth_date;
  std::chrono::system_clock::time_point created_at;
  std::string                           meta;
  int8_range                            allowed_scores;
  tstz_range                            active_window;
  date_range                            vacation_dates;
  text_array                            tags;
  int8_array                            lucky_numbers;
  uuid_array                            related_ids;
};


struct stream_num_dto {
  std::int64_t n;
};


} // namespace


template <>
struct conserv::db::type_codec<user_role> {
  static conserv::db::value encode(user_role r) {
    switch (r) {
      case user_role::guest: return std::string("guest");
      case user_role::user:  return std::string("user");
      case user_role::admin: return std::string("admin");
    }
    throw conserv::db::value_error("invalid user_role enum value");
  }

  static user_role decode(const conserv::db::value& raw) {
    const std::string text = conserv::db::type_codec<std::string>::decode(raw);
    if (text == "guest") return user_role::guest;
    if (text == "user")  return user_role::user;
    if (text == "admin") return user_role::admin;
    throw conserv::db::value_error(std::format("unknown conserv_user_role: '{}'", text));
  }
};


template <>
struct conserv::db::from_row<test_record> {
  static test_record map(const conserv::db::row& r) {
    return test_record{
      .id = r.get<uuid>("id"),
      .email = r.get<std::string>("email"),
      .role = r.get<user_role>("role"),
      .is_active = r.get<bool>("is_active"),
      .score = r.get<std::int64_t>("score"),
      .rating = r.get<double>("rating"),
      .payload = r.get<std::optional<std::vector<std::byte>>>("payload"),
      .bio = r.get<std::optional<std::string>>("bio"),
      .birth_date = r.get<std::chrono::year_month_day>("birth_date"),
      .created_at = r.get<std::chrono::system_clock::time_point>("created_at"),
      .meta = r.get<std::string>("meta"),
      .allowed_scores = r.get<int8_range>("allowed_scores"),
      .active_window = r.get<tstz_range>("active_window"),
      .vacation_dates = r.get<date_range>("vacation_dates"),
      .tags = r.get<text_array>("tags"),
      .lucky_numbers = r.get<int8_array>("lucky_numbers"),
      .related_ids = r.get<uuid_array>("related_ids"),
    };
  }
};


template <>
struct conserv::db::from_row<stream_num_dto> {
  static stream_num_dto map(const conserv::db::row& r) {
    return stream_num_dto{
      .n = r.get<std::int64_t>("n"),
    };
  }
};


class pg_integration_test : public ::testing::Test {
protected:
  void SetUp() override {
    try {
      run_sync([&]() -> awaitable<void> {
        auto conn = co_await connection::connect(make_pg_config());
        EXPECT_TRUE(conn.is_healthy());
        co_await conn.close();
      }());
    } catch (const std::exception& ex) {
      GTEST_SKIP() << "PostgreSQL server unavailable for integration test: " << ex.what();
    }
  }
};


TEST_F(pg_integration_test, reads_and_verifies_all_seeded_types_ranges_and_arrays) {
  run_sync([]() -> awaitable<void> {
    using namespace std::chrono;

    auto db = co_await connection::connect(make_pg_config());

    const auto records = co_await db.query_as<test_record>(R"(
      SELECT
        id, email, role, is_active, score, rating,
        payload, bio, birth_date, created_at, meta,
        allowed_scores, active_window, vacation_dates,
        tags, lucky_numbers, related_ids
      FROM conserv_test_records
      ORDER BY email ASC
    )");

    EXPECT_EQ(records.size(), 3u);
    if (records.size() == 3u) {
      // --- 1. Alice ---
      const auto& alice = records[0];
      EXPECT_EQ(alice.id, *uuid::parse("01949a10-0000-7000-8000-000000000001"));
      EXPECT_EQ(alice.email, "alice@example.com");
      EXPECT_EQ(alice.role, user_role::admin);
      EXPECT_TRUE(alice.is_active);
      EXPECT_EQ(alice.score, 100500);
      EXPECT_DOUBLE_EQ(alice.rating, 98.75);

      EXPECT_TRUE(alice.payload.has_value());
      if (alice.payload.has_value()) {
        EXPECT_EQ(conserv::codec::hex::encode(*alice.payload), "deadbeef01020304");
      }

      EXPECT_EQ(alice.bio, std::optional<std::string>{"Lead C++23 systems engineer"});
      EXPECT_EQ(alice.birth_date, (year_month_day{year{1995}, April, day{12}}));

      const auto expected_alice_ts =
        sys_days{year_month_day{year{2026}, January, day{15}}} +
        hours{10} + minutes{30} + seconds{0} + microseconds{123456};
      EXPECT_EQ(alice.created_at, expected_alice_ts);

      EXPECT_NE(alice.meta.find("\"team\""), std::string::npos);
      EXPECT_NE(alice.meta.find("\"core\""), std::string::npos);

      EXPECT_EQ(alice.allowed_scores, int8_range::closed_open(0, 1000000));

      const auto win_start = sys_days{year_month_day{year{2026}, January, day{1}}};
      const auto win_end = sys_days{year_month_day{year{2027}, January, day{1}}};
      EXPECT_EQ(alice.active_window, tstz_range::closed_open(win_start, win_end));

      EXPECT_EQ(
        alice.vacation_dates,
        date_range::closed_open(
          year_month_day{year{2026}, July, day{1}},
          year_month_day{year{2026}, July, day{15}}
        )
      );

      // Массивы Alice: TEXT[], BIGINT[], UUID[]
      const text_array expected_tags = {"cpp23", "async,fast", "pg\"core"};
      const int8_array expected_nums = {7, 42, 100500};
      const uuid_array expected_uuids = {
        *uuid::parse("01949a10-0000-7000-8000-000000000002"),
        *uuid::parse("01949a10-0000-7000-8000-000000000003"),
      };
      EXPECT_EQ(alice.tags, expected_tags);
      EXPECT_EQ(alice.lucky_numbers, expected_nums);
      EXPECT_EQ(alice.related_ids, expected_uuids);

      // --- 2. Bob ---
      const auto& bob = records[1];
      EXPECT_EQ(bob.id, *uuid::parse("01949a10-0000-7000-8000-000000000002"));
      EXPECT_EQ(bob.email, "bob@example.com");
      EXPECT_EQ(bob.role, user_role::user);
      EXPECT_FALSE(bob.is_active);
      EXPECT_EQ(bob.score, -42);
      EXPECT_DOUBLE_EQ(bob.rating, 12.5);
      EXPECT_FALSE(bob.payload.has_value());
      EXPECT_FALSE(bob.bio.has_value());
      EXPECT_EQ(bob.birth_date, (year_month_day{year{2000}, January, day{1}}));
      EXPECT_EQ(bob.allowed_scores, int8_range::closed_open(-100, 101));
      EXPECT_TRUE(bob.vacation_dates.is_empty());

      const text_array expected_bob_tags = {"backend"};
      const int8_array expected_bob_nums = {-10, 0, 10};
      EXPECT_EQ(bob.tags, expected_bob_tags);
      EXPECT_EQ(bob.lucky_numbers, expected_bob_nums);
      EXPECT_TRUE(bob.related_ids.empty());

      // --- 3. Charlie (пустые массивы и диапазоны) ---
      const auto& charlie = records[2];
      EXPECT_EQ(charlie.role, user_role::guest);
      EXPECT_TRUE(charlie.payload.has_value());
      if (charlie.payload.has_value()) {
        EXPECT_TRUE(charlie.payload->empty());
      }
      EXPECT_TRUE(charlie.allowed_scores.is_empty());
      EXPECT_FALSE(charlie.active_window.lower().has_value());
      EXPECT_TRUE(charlie.active_window.upper().has_value());
      EXPECT_TRUE(charlie.tags.empty());
      EXPECT_TRUE(charlie.lucky_numbers.empty());
      EXPECT_TRUE(charlie.related_ids.empty());
    }

    co_await db.close();
  }());
}


TEST_F(pg_integration_test, filters_by_range_and_array_parameters_and_throws_constraint_error) {
  run_sync([]() -> awaitable<void> {
    auto db = co_await connection::connect(make_pg_config());

    // 1. Поиск по пересечению диапазонов (&&) с параметром int8_range
    const auto search_range = int8_range::closed_open(500, 2000);
    const auto matched_by_range = co_await db.query_one_as<test_record>(R"(
      SELECT
        id, email, role, is_active, score, rating,
        payload, bio, birth_date, created_at, meta,
        allowed_scores, active_window, vacation_dates,
        tags, lucky_numbers, related_ids
      FROM conserv_test_records
      WHERE allowed_scores && $1::int8range
    )", search_range);

    EXPECT_TRUE(matched_by_range.has_value());
    if (matched_by_range.has_value()) {
      EXPECT_EQ(matched_by_range->email, "alice@example.com");
    }

    // 2. Поиск по пересечению массивов (&&) с параметром text_array
    const text_array filter_tags = {"async,fast", "nonexistent"};
    const auto matched_by_array = co_await db.query_one_as<test_record>(R"(
      SELECT
        id, email, role, is_active, score, rating,
        payload, bio, birth_date, created_at, meta,
        allowed_scores, active_window, vacation_dates,
        tags, lucky_numbers, related_ids
      FROM conserv_test_records
      WHERE tags && $1::text[]
    )", filter_tags);

    EXPECT_TRUE(matched_by_array.has_value());
    if (matched_by_array.has_value()) {
      EXPECT_EQ(matched_by_array->email, "alice@example.com");
    }

    // 3. Проверка выброса db::constraint_error при нарушении UNIQUE (SQLSTATE 23505)
    EXPECT_THROW(
      co_await db.execute(R"(
        INSERT INTO conserv_test_records (
          id, email, role, is_active, score, rating,
          birth_date, created_at, allowed_scores, active_window, vacation_dates
        ) VALUES (
          $1, 'alice@example.com', 'user', TRUE, 1, 1.0,
          '2000-01-01', NOW(), '[1,2)', 'empty', 'empty'
        )
      )", uuid::v7()),
      constraint_error
    );

    EXPECT_TRUE(db.is_healthy());
    co_await db.close();
  }());
}


TEST_F(pg_integration_test, transactions_rollback_and_portal_streaming_work_together) {
  run_sync([]() -> awaitable<void> {
    pool pg_pool({
      .connection = make_pg_config(),
      .max_connections = 4,
    });

    // 1. Откат транзакции с массивом и скалярным полем
    {
      auto conn = co_await pg_pool.acquire();
      auto tx = co_await conn.begin(isolation_level::repeatable_read);
      const int8_array temp_nums = {1, 2, 3};
      co_await tx.execute(
        "UPDATE conserv_test_records SET score = 999999, lucky_numbers = $1::bigint[] WHERE email = $2",
        temp_nums,
        "bob@example.com"
      );
      co_await tx.rollback();
    }

    {
      auto conn = co_await pg_pool.acquire();
      const auto row = co_await conn.query_one(
        "SELECT score, lucky_numbers FROM conserv_test_records WHERE email = $1",
        "bob@example.com"
      );
      EXPECT_TRUE(row.has_value());
      if (row.has_value()) {
        EXPECT_EQ(row->get<std::int64_t>("score"), -42);
        const int8_array expected_bob_nums = {-10, 0, 10};
        EXPECT_EQ(row->get<int8_array>("lucky_numbers"), expected_bob_nums);
      }

      // 2. Потоковая выгрузка через порталы PostgreSQL (> 64 строк в одном курсоре)
      std::int64_t sum = 0;
      int count = 0;
      auto gen = conn.stream_as<stream_num_dto>("SELECT generate_series(1, 200)::bigint AS n");
      while (auto item = co_await gen.next()) {
        sum += item->n;
        ++count;
      }

      EXPECT_EQ(count, 200);
      EXPECT_EQ(sum, 20100);
    }
  }());
}
