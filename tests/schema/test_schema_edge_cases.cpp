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
using conserv::schema::parse_error;
using conserv::schema::schema_error;
using conserv::schema::type_mismatch_error;


namespace {


enum class color_kind {
  red,
  green,
  blue,
};


struct empty_collections_dto {
  std::vector<int>              empty_vec{};
  std::map<std::string, int>    empty_map{};
  std::string                   numeric_str;
  std::string                   bool_str;
  std::string                   null_str;
  std::string                   colon_str;

  friend bool operator==(const empty_collections_dto&, const empty_collections_dto&) = default;
};


struct folded_yaml_dto {
  std::string                summary;
  std::string                single_quoted;
  std::optional<std::string> tilde_null;
  bool                       upper_true = false;
  bool                       mixed_false = true;
};


struct validation_dto {
  std::uint8_t                small_num = 0;
  uuid                        id{};
  std::chrono::year_month_day date{};
  color_kind                  color = color_kind::red;
};


struct blob_dto {
  std::string               header;
  std::string               huge_payload;
  std::chrono::milliseconds timeout{0};

  friend bool operator==(const blob_dto&, const blob_dto&) = default;
};


class small_step_stream final : public conserv::io::rw_stream {
public:
  explicit small_step_stream(std::size_t step = 257)
    : step_(step) {
  }

  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (pos_ >= data_.size()) {
      co_return 0;
    }
    const std::size_t take = std::min({buffer.size(), data_.size() - pos_, step_});
    std::memcpy(buffer.data(), data_.data() + pos_, take);
    pos_ += take;
    co_return take;
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    const auto* ptr = reinterpret_cast<const char*>(buffer.data());
    data_.append(ptr, buffer.size());
    co_return buffer.size();
  }

private:
  std::string data_{};
  std::size_t pos_ = 0;
  std::size_t step_ = 257;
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
struct conserv::schema::enum_mapping<color_kind> {
  static constexpr std::array entries = {
    std::pair{color_kind::red,   "red"},
    std::pair{color_kind::green, "green"},
    std::pair{color_kind::blue,  "blue"},
  };
};


// Пользовательский codec для std::chrono::milliseconds (сериализуем как int64 мс)
template <>
struct conserv::schema::codec<std::chrono::milliseconds> {
  static constexpr bool is_specialized = true;

  template <conserv::schema::push_writer Writer>
  static void serialize(Writer& writer, std::chrono::milliseconds v, std::size_t = 0) {
    writer.write_int(v.count());
  }

  template <conserv::schema::pull_reader Reader>
  static std::chrono::milliseconds deserialize(Reader& reader, std::size_t = 0) {
    return std::chrono::milliseconds{reader.read_int()};
  }
};


template <>
struct conserv::schema::descriptor<empty_collections_dto> {
  static constexpr auto fields = std::make_tuple(
    field("empty_vec",   &empty_collections_dto::empty_vec),
    field("empty_map",   &empty_collections_dto::empty_map),
    field("numeric_str", &empty_collections_dto::numeric_str),
    field("bool_str",    &empty_collections_dto::bool_str),
    field("null_str",    &empty_collections_dto::null_str),
    field("colon_str",   &empty_collections_dto::colon_str)
  );
};


template <>
struct conserv::schema::descriptor<folded_yaml_dto> {
  static constexpr auto fields = std::make_tuple(
    field("summary",       &folded_yaml_dto::summary),
    field("single_quoted", &folded_yaml_dto::single_quoted),
    field("tilde_null",    &folded_yaml_dto::tilde_null),
    field("upper_true",    &folded_yaml_dto::upper_true),
    field("mixed_false",   &folded_yaml_dto::mixed_false)
  );
};


template <>
struct conserv::schema::descriptor<validation_dto> {
  static constexpr auto fields = std::make_tuple(
    field("small_num", &validation_dto::small_num, default_value),
    field("id",        &validation_dto::id,        default_value),
    field("date",      &validation_dto::date,      default_value),
    field("color",     &validation_dto::color,     default_value)
  );
};


template <>
struct conserv::schema::descriptor<blob_dto> {
  static constexpr auto fields = std::make_tuple(
    field("header",       &blob_dto::header),
    field("huge_payload", &blob_dto::huge_payload),
    field("timeout",      &blob_dto::timeout)
  );
};


TEST(schema_edge_cases_test, roundtrips_empty_collections_and_ambiguous_yaml_strings) {
  const empty_collections_dto original{
    .empty_vec = {},
    .empty_map = {},
    .numeric_str = "12345",
    .bool_str = "true",
    .null_str = "null",
    .colon_str = "host: 8080",
  };

  // JSON roundtrip
  const std::string json_str = json::encode(original);
  EXPECT_EQ(json::decode<empty_collections_dto>(json_str), original);

  // YAML roundtrip: числовые, булевы и null-подобные строки должны экранироваться в кавычки
  const std::string yaml_str = yaml::encode(original);
  EXPECT_NE(yaml_str.find("empty_vec: []"), std::string::npos);
  EXPECT_NE(yaml_str.find("empty_map: {}"), std::string::npos);
  EXPECT_NE(yaml_str.find("numeric_str: \"12345\""), std::string::npos);
  EXPECT_NE(yaml_str.find("bool_str: \"true\""), std::string::npos);
  EXPECT_NE(yaml_str.find("null_str: \"null\""), std::string::npos);
  EXPECT_NE(yaml_str.find("colon_str: \"host: 8080\""), std::string::npos);

  EXPECT_EQ(yaml::decode<empty_collections_dto>(yaml_str), original);
}


TEST(schema_edge_cases_test, parses_yaml_folded_blocks_single_quotes_and_literals) {
  const std::string_view yaml_doc = R"(
summary: >
  Line one
  line two
  line three
single_quoted: 'It''s a single-quoted string with: colon # and hash'
tilde_null: ~
upper_true: TRUE
mixed_false: False
)";

  const auto dto = yaml::decode<folded_yaml_dto>(yaml_doc);
  EXPECT_EQ(dto.summary, "Line one line two line three\n");
  EXPECT_EQ(dto.single_quoted, "It's a single-quoted string with: colon # and hash");
  EXPECT_FALSE(dto.tilde_null.has_value());
  EXPECT_TRUE(dto.upper_true);
  EXPECT_FALSE(dto.mixed_false);
}


TEST(schema_edge_cases_test, throws_type_mismatch_on_overflow_invalid_uuid_date_and_enum) {
  // Переполнение std::uint8_t (300 > 255)
  EXPECT_THROW((void)json::decode<validation_dto>(R"({"small_num": 300})"), type_mismatch_error);
  EXPECT_THROW((void)yaml::decode<validation_dto>("small_num: -5"), type_mismatch_error);

  // Невалидный UUID
  EXPECT_THROW((void)json::decode<validation_dto>(R"({"id": "not-a-valid-uuid"})"), type_mismatch_error);
  EXPECT_THROW((void)yaml::decode<validation_dto>("id: 12345"), type_mismatch_error);

  // Несуществующая календарная дата (30 февраля)
  EXPECT_THROW((void)json::decode<validation_dto>(R"({"date": "2026-02-30"})"), type_mismatch_error);
  EXPECT_THROW((void)yaml::decode<validation_dto>("date: 2026-13-01"), type_mismatch_error);

  // Неизвестное значение enum
  EXPECT_THROW((void)json::decode<validation_dto>(R"({"color": "yellow"})"), type_mismatch_error);
  EXPECT_THROW((void)yaml::decode<validation_dto>("color: purple"), type_mismatch_error);

  // Несоответствие структурных типов (массив вместо объекта)
  EXPECT_THROW((void)json::decode<validation_dto>("[1, 2, 3]"), parse_error);
  EXPECT_THROW((void)yaml::decode<validation_dto>("- item1\n- item2"), type_mismatch_error);
}


TEST(schema_edge_cases_test, streams_single_giant_string_larger_than_chunk_and_uses_codec) {
  // Строка 25 КБ (больше 8 КБ чанка и 4 КБ порога refill)
  std::string giant(25 * 1024, 'x');
  for (std::size_t i = 0; i < giant.size(); i += 100) {
    giant[i] = 'A' + static_cast<char>((i / 100) % 26);
  }

  const blob_dto original{
    .header = "large-transfer",
    .huge_payload = std::move(giant),
    .timeout = std::chrono::milliseconds{4500},
  };

  small_step_stream stream(311);
  run_sync(json::encode(original, stream));

  const auto decoded = run_sync(json::decode<blob_dto>(stream));
  EXPECT_EQ(decoded, original);
  EXPECT_EQ(decoded.timeout.count(), 4500);
}
