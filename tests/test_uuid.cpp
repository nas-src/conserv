#include <gtest/gtest.h>

import std;
import conserv;

using conserv::uuid;


TEST(uuid_test, default_constructed_is_nil) {
  uuid id;
  EXPECT_TRUE(id.is_nil());
  EXPECT_EQ(id, uuid::nil());
  EXPECT_EQ(id.version(), 0u);
  EXPECT_EQ(id.to_string(), "00000000-0000-0000-0000-000000000000");
}


TEST(uuid_test, max_uuid_has_all_ones) {
  uuid id = uuid::max();
  EXPECT_FALSE(id.is_nil());
  EXPECT_EQ(id.to_string(), "ffffffff-ffff-ffff-ffff-ffffffffffff");
}


TEST(uuid_test, v4_generates_valid_rfc9562_format_and_unique_values) {
  const uuid a = uuid::v4();
  const uuid b = uuid::v4();

  EXPECT_FALSE(a.is_nil());
  EXPECT_FALSE(b.is_nil());
  EXPECT_NE(a, b);
  EXPECT_EQ(a.version(), 4u);
  EXPECT_EQ(b.version(), 4u);

  // Проверяем биты варианта RFC (10xxxxxx -> 0x80..0xBF в 8-м индексе)
  EXPECT_EQ(a.bytes()[8] & 0xC0u, 0x80u);
  EXPECT_EQ(b.bytes()[8] & 0xC0u, 0x80u);

  const std::string str = a.to_string();
  EXPECT_EQ(str.size(), 36u);
  EXPECT_EQ(str[8], '-');
  EXPECT_EQ(str[13], '-');
  EXPECT_EQ(str[14], '4');
  EXPECT_EQ(str[18], '-');
  EXPECT_EQ(str[23], '-');
}


TEST(uuid_test, v7_is_strictly_monotonic_even_in_tight_loop) {
  std::size_t count = 10'000;
  std::vector<uuid> ids;
  ids.reserve(count);

  for (std::size_t i = 0; i < count; ++i) {
    ids.push_back(uuid::v7());
  }

  for (std::size_t i = 0; i < count; ++i) {
    EXPECT_EQ(ids[i].version(), 7u);
    EXPECT_EQ(ids[i].bytes()[8] & 0xC0u, 0x80u);
    if (i > 0) {
      // Строгая монотонность как побайтово (<), так и лексикографически по строке
      EXPECT_LT(ids[i - 1], ids[i]);
      EXPECT_LT(ids[i - 1].to_string(), ids[i].to_string());
    }
  }
}


TEST(uuid_test, parses_hyphenated_compact_and_braced_strings) {
  constexpr std::string_view canonical = "550e8400-e29b-41d4-a716-446655440000";
  constexpr std::string_view upper_compact = "550E8400E29B41D4A716446655440000";
  constexpr std::string_view braced = "{550e8400-e29b-41d4-a716-446655440000}";

  const auto p1 = uuid::parse(canonical);
  const auto p2 = uuid::parse(upper_compact);
  const auto p3 = uuid::parse(braced);

  ASSERT_TRUE(p1.has_value());
  ASSERT_TRUE(p2.has_value());
  ASSERT_TRUE(p3.has_value());

  EXPECT_EQ(*p1, *p2);
  EXPECT_EQ(*p1, *p3);
  EXPECT_EQ(p1->to_string(), canonical);
  EXPECT_EQ(p1->version(), 4u);
}


TEST(uuid_test, parse_rejects_invalid_inputs) {
  EXPECT_FALSE(uuid::parse("").has_value());
  EXPECT_FALSE(uuid::parse("not-a-uuid").has_value());
  EXPECT_FALSE(uuid::parse("550e8400-e29b-41d4-a716-44665544000").has_value());
  EXPECT_FALSE(uuid::parse("550e8400-e29b-41d4-a716-4466554400000").has_value());
  EXPECT_FALSE(uuid::parse("550e8400xe29b-41d4-a716-446655440000").has_value());
  EXPECT_FALSE(uuid::parse("550e8400-e29b-41d4-a716-44665544000g").has_value());
  EXPECT_FALSE(uuid::parse("{550e8400-e29b-41d4-a716-446655440000").has_value());
}


TEST(uuid_test, supports_std_formatter_and_std_hash) {
  const uuid id = uuid::v7();
  EXPECT_EQ(std::format("{}", id), id.to_string());

  std::unordered_map<uuid, int> map;
  map.emplace(id, 42);
  EXPECT_EQ(map.at(id), 42);
}
