#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
import conserv.schema;

namespace json = conserv::schema::json;
namespace yaml = conserv::schema::yaml;
using conserv::awaitable;
using conserv::event_loop;
using conserv::schema::default_value;
using conserv::schema::field;
using conserv::schema::field_validation_error;
using conserv::schema::max_len;
using conserv::schema::max_val;
using conserv::schema::min_len;
using conserv::schema::min_val;
using conserv::schema::non_empty;
using conserv::schema::range;
using conserv::schema::regex;
using conserv::schema::validate;


namespace {


struct account_dto {
  std::string                username;
  int                        age = 18;
  double                     discount = 0.0;
  std::vector<std::string>   roles{};
  std::optional<std::string> promo_code{};
  std::string                invite_code = "ORG-001";

  friend bool operator==(const account_dto&, const account_dto&) = default;
};


struct invalid_default_dto {
  int port = 0; // По умолчанию 0, что нарушит range(1024, 65535) при отсутствии поля
};


struct date_range_dto {
  std::chrono::year_month_day from{};
  std::chrono::year_month_day to{};
};


struct password_reset_dto {
  std::string password;
  std::string confirm;
};


class memory_read_stream final : public conserv::io::read_stream {
public:
  explicit memory_read_stream(std::string_view data)
    : data_(data) {
  }

  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (pos_ >= data_.size()) {
      co_return 0;
    }
    const std::size_t n = std::min(buffer.size(), data_.size() - pos_);
    std::memcpy(buffer.data(), data_.data() + pos_, n);
    pos_ += n;
    co_return n;
  }

private:
  std::string_view data_;
  std::size_t      pos_ = 0;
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


} // namespace


template <>
struct conserv::schema::descriptor<account_dto> {
  static constexpr auto fields = std::make_tuple(
    field(
      "username",
      &account_dto::username,
      non_empty(),
      min_len(3),
      max_len(20),
      regex("[a-zA-Z0-9_]+")
    ),
    field(
      "age",
      &account_dto::age,
      default_value,
      range(18, 120)
    ),
    field(
      "discount",
      &account_dto::discount,
      default_value,
      min_val(0.0),
      max_val(100.0)
    ),
    field(
      "roles",
      &account_dto::roles,
      non_empty(),
      max_len(3)
    ),
    field(
      "promo_code",
      &account_dto::promo_code,
      min_len(6),
      regex("PROMO-[0-9]{4}")
    ),
    field(
      "invite_code",
      &account_dto::invite_code,
      default_value,
      validate([](const std::string& s) { return s.starts_with("ORG-"); }, "must start with ORG-"),
      [](const std::string& s) -> bool { return s.size() == 7; }
    )
  );
};


template <>
struct conserv::schema::descriptor<invalid_default_dto> {
  static constexpr auto fields = std::make_tuple(
    field("port", &invalid_default_dto::port, default_value, range(1024, 65535))
  );
};


template <>
struct conserv::schema::descriptor<date_range_dto> {
  static constexpr auto fields = std::make_tuple(
    field("from", &date_range_dto::from),
    field("to",   &date_range_dto::to)
  );

  static std::optional<std::string_view> validate(const date_range_dto& d) noexcept {
    if (d.from > d.to) {
      return "'from' date must not be later than 'to' date";
    }
    return std::nullopt;
  }
};


template <>
struct conserv::schema::descriptor<password_reset_dto> {
  static constexpr auto fields = std::make_tuple(
    field("password", &password_reset_dto::password, min_len(8)),
    field("confirm",  &password_reset_dto::confirm,  min_len(8))
  );

  static bool validate(const password_reset_dto& p) noexcept {
    return p.password == p.confirm;
  }
};


TEST(schema_validation_test, accepts_valid_dto_in_json_yaml_and_stream) {
  const std::string_view valid_json = R"({
    "username": "alice_42",
    "age": 29,
    "discount": 15.5,
    "roles": ["admin", "auditor"],
    "promo_code": "PROMO-2026",
    "invite_code": "ORG-777"
  })";

  const auto dto = json::decode<account_dto>(valid_json);
  EXPECT_EQ(dto.username, "alice_42");
  EXPECT_EQ(dto.age, 29);
  EXPECT_DOUBLE_EQ(dto.discount, 15.5);
  EXPECT_EQ(dto.roles, (std::vector<std::string>{"admin", "auditor"}));
  ASSERT_TRUE(dto.promo_code.has_value());
  EXPECT_EQ(*dto.promo_code, "PROMO-2026");
  EXPECT_EQ(dto.invite_code, "ORG-777");

  // Потоковое декодирование через io::read_stream (deserialize_from)
  memory_read_stream stream(valid_json);
  const auto streamed = run_sync(json::decode<account_dto>(stream));
  EXPECT_EQ(streamed, dto);

  // То же самое через YAML
  const std::string yaml_str = yaml::encode(dto);
  EXPECT_EQ(yaml::decode<account_dto>(yaml_str), dto);
}


TEST(schema_validation_test, skips_validators_on_nullopt_and_validates_defaults) {
  // promo_code отсутствует (std::nullopt) -> валидаторы min_len/regex не срабатывают
  // age, discount, invite_code отсутствуют -> используются валидные значения по умолчанию
  const std::string_view minimal_json = R"({
    "username": "bob",
    "roles": ["user"]
  })";

  const auto dto = json::decode<account_dto>(minimal_json);
  EXPECT_EQ(dto.username, "bob");
  EXPECT_EQ(dto.age, 18);
  EXPECT_DOUBLE_EQ(dto.discount, 0.0);
  EXPECT_FALSE(dto.promo_code.has_value());
  EXPECT_EQ(dto.invite_code, "ORG-001");

  // Если значение по умолчанию нарушает валидатор (port = 0 при range(1024, 65535)) — выбрасывается ошибка
  try {
    (void)json::decode<invalid_default_dto>("{}");
    FAIL() << "Expected field_validation_error for invalid default value";
  } catch (const field_validation_error& err) {
    EXPECT_EQ(err.field_name(), "port");
  }
}


TEST(schema_validation_test, rejects_invalid_fields_with_field_name_and_reason) {
  auto expect_field_error = [](std::string_view payload, std::string_view expected_field, std::string_view expected_substr = "") {
    try {
      (void)json::decode<account_dto>(payload);
      FAIL() << "Expected field_validation_error for payload: " << payload;
    } catch (const field_validation_error& err) {
      EXPECT_EQ(err.field_name(), expected_field);
      if (!expected_substr.empty()) {
        EXPECT_NE(err.reason().find(expected_substr), std::string_view::npos)
          << "Actual reason: " << err.reason();
      }
    }
  };

  // 1. non_empty() и min_len() на строке
  expect_field_error(R"({"username": "", "roles": ["user"]})", "username", "empty");
  expect_field_error(R"({"username": "ab", "roles": ["user"]})", "username", "at least 3");

  // 2. regex() на строке
  expect_field_error(R"({"username": "bad-name!", "roles": ["user"]})", "username", "pattern");

  // 3. range(18, 120) на числе
  expect_field_error(R"({"username": "alice", "age": 17, "roles": ["user"]})", "age", "between 18 and 120");
  expect_field_error(R"({"username": "alice", "age": 121, "roles": ["user"]})", "age", "between 18 and 120");

  // 4. min_val / max_val на double
  expect_field_error(R"({"username": "alice", "discount": -1.0, "roles": ["user"]})", "discount", ">= 0");
  expect_field_error(R"({"username": "alice", "discount": 105.0, "roles": ["user"]})", "discount", "<= 100");

  // 5. non_empty() и max_len(3) на std::vector
  expect_field_error(R"({"username": "alice", "roles": []})", "roles", "empty");
  expect_field_error(R"({"username": "alice", "roles": ["a", "b", "c", "d"]})", "roles", "at most 3");

  // 6. Валидатор на заданном std::optional
  expect_field_error(R"({"username": "alice", "roles": ["user"], "promo_code": "INVALID"})", "promo_code", "pattern");

  // 7. Пользовательские валидаторы (validate(...) со своей строкой и лямбда, возвращающая bool)
  expect_field_error(R"({"username": "alice", "roles": ["user"], "invite_code": "BAD-123"})", "invite_code", "must start with ORG-");
  expect_field_error(R"({"username": "alice", "roles": ["user"], "invite_code": "ORG-12345"})", "invite_code", "constraint check failed");
}


TEST(schema_validation_test, validates_whole_object_and_preserves_exception_hierarchy) {
  using conserv::schema::validation_error;

  // 1. Валидный диапазон дат проходит проверку
  const auto valid_range = json::decode<date_range_dto>(R"({"from": "2026-01-10", "to": "2026-01-20"})");
  EXPECT_LE(valid_range.from, valid_range.to);

  // 2. Нарушение кросс-полевой валидации (from > to) выбрасывает validation_error
  try {
    (void)json::decode<date_range_dto>(R"({"from": "2026-05-01", "to": "2026-04-01"})");
    FAIL() << "Expected validation_error";
  } catch (const validation_error& err) {
    EXPECT_EQ(err.reason(), "'from' date must not be later than 'to' date");
  }

  // 3. Кросс-полевая валидация с возвратом bool
  EXPECT_NO_THROW((void)json::decode<password_reset_dto>(R"({"password": "secret123", "confirm": "secret123"})"));
  EXPECT_THROW((void)json::decode<password_reset_dto>(R"({"password": "secret123", "confirm": "different"})"), validation_error);

  // 4. Ошибка отдельного поля (field_validation_error) также перехватывается как базовый validation_error
  EXPECT_THROW((void)json::decode<password_reset_dto>(R"({"password": "123", "confirm": "123"})"), validation_error);
}

