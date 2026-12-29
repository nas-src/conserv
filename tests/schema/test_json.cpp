#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
import conserv.schema;

namespace json = conserv::schema::json;
using conserv::awaitable;
using conserv::event_loop;
using conserv::schema::default_value;
using conserv::schema::field;
using conserv::schema::parse_error;
using conserv::schema::schema_error;


namespace {


struct json_sample_dto {
  bool                        flag_true = false;
  bool                        flag_false = true;
  std::int64_t                int_neg = 0;
  double                      float_exp = 0.0;
  std::string                 escaped;
  std::string                 emoji;
  std::string                 cyrillic;
  std::optional<std::string>  opt_null;
  std::vector<int>            numbers;
  std::map<std::string, int>  scores;

  friend bool operator==(const json_sample_dto&, const json_sample_dto&) = default;
};


struct log_entry_dto {
  std::int64_t id = 0;
  std::string  message;

  friend bool operator==(const log_entry_dto&, const log_entry_dto&) = default;
};


/// @brief Простой поток в памяти для тестирования чанковой записи/чтения (> 8 КБ).
class chunked_memory_stream final : public conserv::io::rw_stream {
public:
  explicit chunked_memory_stream(std::size_t max_read_step = 512)
    : max_read_step_(max_read_step) {
  }

  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (read_pos_ >= data_.size()) {
      co_return 0;
    }
    const std::size_t avail = data_.size() - read_pos_;
    const std::size_t take = std::min({buffer.size(), avail, max_read_step_});
    std::memcpy(buffer.data(), data_.data() + read_pos_, take);
    read_pos_ += take;
    co_return take;
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    ++write_calls_;
    const auto* ptr = reinterpret_cast<const char*>(buffer.data());
    data_.append(ptr, buffer.size());
    co_return buffer.size();
  }

  std::size_t write_calls() const noexcept { return write_calls_; }
  const std::string& str() const noexcept { return data_; }

private:
  std::string data_{};
  std::size_t read_pos_ = 0;
  std::size_t max_read_step_ = 512;
  std::size_t write_calls_ = 0;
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
struct conserv::schema::descriptor<json_sample_dto> {
  static constexpr auto fields = std::make_tuple(
    field("flag_true",  &json_sample_dto::flag_true),
    field("flag_false", &json_sample_dto::flag_false),
    field("int_neg",    &json_sample_dto::int_neg),
    field("float_exp",  &json_sample_dto::float_exp),
    field("escaped",    &json_sample_dto::escaped),
    field("emoji",      &json_sample_dto::emoji),
    field("cyrillic",   &json_sample_dto::cyrillic),
    field("opt_null",   &json_sample_dto::opt_null),
    field("numbers",    &json_sample_dto::numbers),
    field("scores",     &json_sample_dto::scores)
  );
};


template <>
struct conserv::schema::descriptor<log_entry_dto> {
  static constexpr auto fields = std::make_tuple(
    field("id",      &log_entry_dto::id),
    field("message", &log_entry_dto::message)
  );
};


TEST(schema_json_test, decodes_primitives_escapes_utf16_surrogates_and_skips_unknown_fields) {
  const std::string_view raw = R"({
    "unknown_nested": {"arr": [1, true, null, {"deep": "ignored"}], "flag": false},
    "flag_true": true,
    "flag_false": false,
    "int_neg": -42,
    "float_exp": 1.25e2,
    "escaped": "line1\nline2\t\"quoted\"\\slash",
    "emoji": "\uD83D\uDE00",
    "cyrillic": "\u041F\u0440\u0438\u0432\u0435\u0442",
    "opt_null": null,
    "numbers": [10, 20, 30],
    "scores": {"alpha": 1, "beta": 2},
    "trailing_unknown": [1, 2, 3]
  })";

  const auto dto = json::decode<json_sample_dto>(raw);
  EXPECT_TRUE(dto.flag_true);
  EXPECT_FALSE(dto.flag_false);
  EXPECT_EQ(dto.int_neg, -42);
  EXPECT_DOUBLE_EQ(dto.float_exp, 125.0);
  EXPECT_EQ(dto.escaped, "line1\nline2\t\"quoted\"\\slash");
  EXPECT_EQ(dto.emoji, "😀");
  EXPECT_EQ(dto.cyrillic, "Привет");
  EXPECT_FALSE(dto.opt_null.has_value());
  EXPECT_EQ(dto.numbers, (std::vector<int>{10, 20, 30}));
  EXPECT_EQ(dto.scores.at("alpha"), 1);
  EXPECT_EQ(dto.scores.at("beta"), 2);

  // Обратная сериализация (compact и pretty)
  const std::string pretty = json::encode(dto, {.pretty = true, .indent_size = 2});
  EXPECT_NE(pretty.find("\n  \"int_neg\": -42,\n"), std::string::npos);
  EXPECT_EQ(json::decode<json_sample_dto>(pretty), dto);
}


TEST(schema_json_test, streams_large_payload_in_chunks_over_io_streams) {
  std::vector<log_entry_dto> entries;
  entries.reserve(500);
  for (std::int64_t i = 0; i < 500; ++i) {
    entries.push_back(log_entry_dto{
      .id = i,
      .message = std::format("event_payload_{}_with_some_extra_text_to_exceed_8kb_buffer", i),
    });
  }

  chunked_memory_stream stream(333); // Читаем мелкими порциями по 333 байта
  run_sync(json::encode(entries, stream));

  // Размер JSON > 30 КБ -> при чанке 8 КБ должно быть несколько вызовов write()
  EXPECT_GT(stream.str().size(), 20000u);
  EXPECT_GE(stream.write_calls(), 3u);

  const auto decoded = run_sync(json::decode<std::vector<log_entry_dto>>(stream));
  EXPECT_EQ(decoded, entries);
}


TEST(schema_json_test, reports_line_and_column_on_syntax_errors_and_rejects_nan) {
  const std::string_view bad_json = "{\n  \"id\": 1,\n  \"message\": 012\n}";
  try {
    (void)json::decode<log_entry_dto>(bad_json);
    FAIL() << "Expected parse_error";
  } catch (const parse_error& err) {
    EXPECT_EQ(err.line(), 3u);
    EXPECT_GT(err.column(), 1u);
  }

  EXPECT_THROW((void)json::decode<std::string>(R"("\uD800")"), parse_error);
  EXPECT_THROW((void)json::decode<log_entry_dto>(R"({"id": 1, "message": "ok"} extra)"), parse_error);

  const double nan_val = std::numeric_limits<double>::quiet_NaN();
  EXPECT_THROW((void)json::encode(nan_val), schema_error);
}
