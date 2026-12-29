#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
import conserv.schema;

namespace json = conserv::schema::json;
namespace yaml = conserv::schema::yaml;
using conserv::awaitable;
using conserv::event_loop;
using conserv::uuid;
using conserv::schema::default_value;
using conserv::schema::field;
using conserv::schema::missing_field_error;
using conserv::schema::parse_error;
using conserv::schema::read_only;
using conserv::schema::skip_if_null;
using conserv::schema::write_only;


namespace {


enum class service_env {
  dev,
  staging,
  prod,
};


struct endpoint_dto {
  std::string   host = "127.0.0.1";
  std::uint16_t port = 8080;

  friend bool operator==(const endpoint_dto&, const endpoint_dto&) = default;
};


struct app_config_dto {
  uuid                                service_id{};
  std::string                         name;
  service_env                         env = service_env::dev;
  std::chrono::year_month_day         release_date{};
  std::optional<std::string>          description{};
  std::string                         secret_token = "initial-secret";
  std::string                         computed_tag = "auto-tag";
  std::vector<endpoint_dto>           endpoints{};
  std::map<std::string, std::int64_t> limits{};

  friend bool operator==(const app_config_dto&, const app_config_dto&) = default;
};


class simple_memory_stream final : public conserv::io::rw_stream {
public:
  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (pos_ >= data_.size()) co_return 0;
    const std::size_t n = std::min(buffer.size(), data_.size() - pos_);
    std::memcpy(buffer.data(), data_.data() + pos_, n);
    pos_ += n;
    co_return n;
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    data_.append(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    co_return buffer.size();
  }

  const std::string& str() const noexcept { return data_; }

private:
  std::string data_{};
  std::size_t pos_ = 0;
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
struct conserv::schema::enum_mapping<service_env> {
  static constexpr std::array entries = {
    std::pair{service_env::dev,     "dev"},
    std::pair{service_env::staging, "staging"},
    std::pair{service_env::prod,    "prod"},
  };
};


template <>
struct conserv::schema::descriptor<endpoint_dto> {
  static constexpr auto fields = std::make_tuple(
    field("host", &endpoint_dto::host, default_value),
    field("port", &endpoint_dto::port, default_value)
  );
};


template <>
struct conserv::schema::descriptor<app_config_dto> {
  static constexpr auto fields = std::make_tuple(
    field("service_id",   &app_config_dto::service_id),
    field("name",         &app_config_dto::name),
    field("env",          &app_config_dto::env,          default_value),
    field("release_date", &app_config_dto::release_date),
    field("description",  &app_config_dto::description,  skip_if_null),
    field("secret_token", &app_config_dto::secret_token, read_only),
    field("computed_tag", &app_config_dto::computed_tag, write_only),
    field("endpoints",    &app_config_dto::endpoints,    default_value),
    field("limits",       &app_config_dto::limits,       default_value)
  );
};


TEST(schema_dto_test, roundtrips_same_dto_across_json_and_yaml_zero_dom) {
  using namespace std::chrono;

  const app_config_dto original{
    .service_id = *uuid::parse("01949a10-0000-7000-8000-000000000099"),
    .name = "billing-gateway",
    .env = service_env::prod,
    .release_date = year_month_day{year{2026}, December, day{25}},
    .description = std::nullopt,
    .secret_token = "super-secret",
    .computed_tag = "v2.4.0",
    .endpoints = {
      {.host = "10.0.0.1", .port = 8080},
      {.host = "10.0.0.2", .port = 9090},
    },
    .limits = {
      {"max_connections", 1000},
      {"rate_per_sec", 250},
    },
  };

  const std::string json_str = json::encode(original, {.pretty = true});
  const std::string yaml_str = yaml::encode(original);

  EXPECT_EQ(json_str.find("description"), std::string::npos);
  EXPECT_EQ(json_str.find("super-secret"), std::string::npos);
  EXPECT_NE(json_str.find("\"computed_tag\": \"v2.4.0\""), std::string::npos);

  EXPECT_EQ(yaml_str.find("description"), std::string::npos);
  EXPECT_EQ(yaml_str.find("super-secret"), std::string::npos);
  EXPECT_NE(yaml_str.find("computed_tag: v2.4.0"), std::string::npos);

  const auto from_json = json::decode<app_config_dto>(json_str);
  const auto from_yaml = yaml::decode<app_config_dto>(yaml_str);

  EXPECT_EQ(from_json, from_yaml);
  EXPECT_EQ(from_json.service_id, original.service_id);
  EXPECT_EQ(from_json.name, "billing-gateway");
  EXPECT_EQ(from_json.env, service_env::prod);
  EXPECT_EQ(from_json.release_date, original.release_date);
  EXPECT_FALSE(from_json.description.has_value());
  EXPECT_EQ(from_json.secret_token, "initial-secret");
  EXPECT_EQ(from_json.computed_tag, "auto-tag");
  EXPECT_EQ(from_json.endpoints, original.endpoints);
  EXPECT_EQ(from_json.limits, original.limits);

  // Потоковая запись и чтение YAML через io::rw_stream
  simple_memory_stream yaml_stream;
  run_sync(yaml::encode(original, yaml_stream));
  const auto streamed_yaml = run_sync(yaml::decode<app_config_dto>(yaml_stream));
  EXPECT_EQ(streamed_yaml, from_yaml);
}


TEST(schema_yaml_test, parses_comments_multiline_blocks_unknown_fields_and_errors) {
  const std::string_view yaml_doc = R"(
---
# Конфигурация сервиса с комментариями, неизвестными секциями и многострочным описанием
service_id: "01949a10-0000-7000-8000-000000000001"
name: "007-service"
unknown_section:
  nested_key: value
  nested_list:
    - one
    - two
release_date: 2026-05-01
description: |
  First line of notes
  Second line of notes
secret_token: "loaded-from-yaml"
endpoints:
  - host: api.internal
    port: 443
  - host: 127.0.0.1
...
)";

  const auto cfg = yaml::decode<app_config_dto>(yaml_doc);
  EXPECT_EQ(cfg.name, "007-service");
  EXPECT_EQ(cfg.env, service_env::dev);
  EXPECT_EQ(cfg.secret_token, "loaded-from-yaml");
  ASSERT_TRUE(cfg.description.has_value());
  EXPECT_EQ(*cfg.description, "First line of notes\nSecond line of notes\n");

  ASSERT_EQ(cfg.endpoints.size(), 2u);
  EXPECT_EQ(cfg.endpoints[0], (endpoint_dto{.host = "api.internal", .port = 443}));
  EXPECT_EQ(cfg.endpoints[1], (endpoint_dto{.host = "127.0.0.1", .port = 8080}));

  // Отсутствие обязательного поля (name) выбрасывает missing_field_error
  const std::string_view incomplete_yaml = R"(
service_id: "01949a10-0000-7000-8000-000000000001"
release_date: 2026-05-01
)";
  EXPECT_THROW((void)yaml::decode<app_config_dto>(incomplete_yaml), missing_field_error);

  // Табуляция в отступах YAML запрещена
  EXPECT_THROW((void)yaml::decode<app_config_dto>("name: test\n\tenv: dev"), parse_error);
}
