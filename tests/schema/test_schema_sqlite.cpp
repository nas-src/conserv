#include <gtest/gtest.h>

import std;
import conserv;
import conserv.db;
import conserv.db.sqlite;
import conserv.schema;

namespace json = conserv::schema::json;
namespace yaml = conserv::schema::yaml;
using conserv::awaitable;
using conserv::event_loop;
using conserv::uuid;
using conserv::schema::default_value;
using conserv::schema::field;
using conserv::schema::db::json_column;

namespace {

enum class user_role {
  guest,
  member,
  admin,
};

struct user_profile {
  std::string              theme = "light";
  std::vector<std::string> tags{};
  std::map<std::string, int> quotas{};

  friend bool operator==(const user_profile&, const user_profile&) = default;
};

struct user_dto {
  uuid                        id{};
  std::string                 email;
  user_role                   role = user_role::guest;
  bool                        active = true;
  std::chrono::year_month_day joined_at{};
  std::optional<std::string>  bio{};
  user_profile                profile{};

  friend bool operator==(const user_dto&, const user_dto&) = default;
};

template <typename T>
T run_sync(awaitable<T> coro) {
  event_loop loop;
  std::optional<T> res;
  std::exception_ptr err;
  auto tsk = [&]() -> conserv::task {
    try {
      res.emplace(co_await std::move(coro));
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };
  loop.spawn(tsk());
  loop.run();
  if (err) std::rethrow_exception(err);
  return std::move(*res);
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
  if (err) std::rethrow_exception(err);
}

} // namespace

template <>
struct conserv::schema::enum_mapping<user_role> {
  static constexpr std::array entries = {
    std::pair{user_role::guest,  "guest"},
    std::pair{user_role::member, "member"},
    std::pair{user_role::admin,  "admin"},
  };
};

template <>
struct conserv::schema::descriptor<user_profile> {
  static constexpr auto fields = std::make_tuple(
    field("theme",  &user_profile::theme,  default_value),
    field("tags",   &user_profile::tags,   default_value),
    field("quotas", &user_profile::quotas, default_value)
  );
};

template <>
struct conserv::schema::descriptor<user_dto> {
  static constexpr auto fields = std::make_tuple(
    field("id",        &user_dto::id),
    field("email",     &user_dto::email),
    field("role",      &user_dto::role,    default_value),
    field("active",    &user_dto::active,  default_value),
    field("joined_at", &user_dto::joined_at),
    field("bio",       &user_dto::bio),
    field("profile",   &user_dto::profile, default_value)
  );
};

TEST(schema_sqlite_test, maps_rows_to_dto_with_enum_and_nested_json_column) {
  using namespace std::chrono;

  run_sync([]() -> awaitable<void> {
    auto conn = co_await conserv::db::sqlite::connection::open({.path = ":memory:"});

    co_await conn.execute(R"(
      CREATE TABLE users (
        id         TEXT PRIMARY KEY,
        email      TEXT NOT NULL,
        role       TEXT NOT NULL,
        active     INTEGER NOT NULL,
        joined_at  TEXT NOT NULL,
        bio        TEXT,
        profile    TEXT NOT NULL,
        extra_col  TEXT NOT NULL
      )
    )");

    const user_dto alice{
      .id = *uuid::parse("01949a10-0000-7000-8000-000000000010"),
      .email = "alice@example.com",
      .role = user_role::admin,
      .active = true,
      .joined_at = year_month_day{year{2026}, December, day{25}},
      .bio = "Platform architect",
      .profile = {
        .theme = "dark",
        .tags = {"c++23", "coroutines", "sqlite"},
        .quotas = {{"rps", 5000}, {"storage_gb", 100}},
      },
    };

    const user_dto bob{
      .id = *uuid::parse("01949a10-0000-7000-8000-000000000020"),
      .email = "bob@example.com",
      .role = user_role::member,
      .active = false,
      .joined_at = year_month_day{year{2026}, January, day{15}},
      .bio = std::nullopt,
      .profile = {
        .theme = "light",
        .tags = {},
        .quotas = {},
      },
    };

    // Вставка с использованием enum_mapping (user_role) и json_column (user_profile)
    co_await conn.execute(
      "INSERT INTO users (id, email, role, active, joined_at, bio, profile, extra_col) "
      "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)",
      alice.id, alice.email, alice.role, alice.active, alice.joined_at,
      alice.bio, json_column{alice.profile}, "ignored-by-dto"
    );

    co_await conn.execute(
      "INSERT INTO users (id, email, role, active, joined_at, bio, profile, extra_col) "
      "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8)",
      bob.id, bob.email, bob.role, bob.active, bob.joined_at,
      bob.bio, json_column{bob.profile}, "also-ignored"
    );

    // 1. query_one_as<user_dto> с фильтрацией по enum-параметру
    const auto loaded_alice = co_await conn.query_one_as<user_dto>(
      "SELECT id, email, role, active, joined_at, bio, profile, extra_col "
      "FROM users WHERE role = ?1",
      user_role::admin
    );
    EXPECT_TRUE(loaded_alice.has_value());
    if (!loaded_alice.has_value()) co_return;
    EXPECT_EQ(*loaded_alice, alice);

    // 2. query_as<user_dto> для всех строк
    const auto all_users = co_await conn.query_as<user_dto>(
      "SELECT id, email, role, active, joined_at, bio, profile FROM users ORDER BY email ASC"
    );
    EXPECT_EQ(all_users.size(), 2u);
    if (all_users.size() != 2u) co_return;
    EXPECT_EQ(all_users[0], alice);
    EXPECT_EQ(all_users[1], bob);

    // 3. Потоковый stream_as<user_dto>
    std::vector<user_dto> streamed_users;
    auto gen = conn.stream_as<user_dto>(
      "SELECT id, email, role, active, joined_at, bio, profile FROM users ORDER BY email ASC"
    );
    while (auto item = co_await gen.next()) {
      streamed_users.push_back(std::move(*item));
    }
    EXPECT_EQ(streamed_users, all_users);

    // 4. Сквозной roundtrip: результат из SQLite -> JSON -> YAML -> DTO
    const std::string json_payload = json::encode(all_users, {.pretty = true});
    const auto from_json = json::decode<std::vector<user_dto>>(json_payload);
    EXPECT_EQ(from_json, all_users);

    const std::string yaml_payload = yaml::encode(from_json);
    const auto from_yaml = yaml::decode<std::vector<user_dto>>(yaml_payload);
    EXPECT_EQ(from_yaml, all_users);
  }());
}
