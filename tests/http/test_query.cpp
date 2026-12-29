#include <gtest/gtest.h>

import std;
import conserv.http;

using namespace conserv::http;


TEST(query_view_test, parse_empty_and_ampersands_only) {
  auto empty = query_view::parse("");
  EXPECT_TRUE(empty.params().empty());
  EXPECT_FALSE(empty.value("a").has_value());

  auto only_amps = query_view::parse("&&&");
  EXPECT_TRUE(only_amps.params().empty());
}


TEST(query_view_test, parse_basic_and_edge_cases) {
  // Проверяем:
  // - обычные пары key=value
  // - параметр без '=' (flag) -> value == ""
  // - параметр с '=' и пустым значением (empty=) -> value == ""
  // - знак '=' внутри значения (token=abc=123==)
  // - пустые сегменты (&&)
  const std::string raw = "page=2&flag&&empty=&token=abc=123==&limit=50";
  auto view = query_view::parse(raw);

  EXPECT_EQ(view.params().size(), 5);
  EXPECT_EQ(view.value("page"), "2");
  EXPECT_EQ(view.value("limit"), "50");
  EXPECT_EQ(view.value("token"), "abc=123==");

  ASSERT_TRUE(view.value("flag").has_value());
  EXPECT_EQ(*view.value("flag"), "");

  ASSERT_TRUE(view.value("empty").has_value());
  EXPECT_EQ(*view.value("empty"), "");

  EXPECT_FALSE(view.value("missing").has_value());
}


TEST(query_view_test, case_sensitivity) {
  auto view = query_view::parse("id=10&ID=20&Id=30");

  EXPECT_EQ(view.value("id"), "10");
  EXPECT_EQ(view.value("ID"), "20");
  EXPECT_EQ(view.value("Id"), "30");
  EXPECT_FALSE(view.value("iD").has_value());
}


TEST(query_view_test, multiple_values_for_same_key) {
  auto view = query_view::parse("tag=cpp&other=1&tag=async&tag=http");

  auto tags = view.params("tag");
  ASSERT_EQ(tags.size(), 3);

  std::vector<std::string_view> values;
  for (const auto& p : tags) {
    EXPECT_EQ(p.name(), "tag");
    values.push_back(p.value());
  }

  EXPECT_NE(std::ranges::find(values, "cpp"), values.end());
  EXPECT_NE(std::ranges::find(values, "async"), values.end());
  EXPECT_NE(std::ranges::find(values, "http"), values.end());
}


TEST(query_test, initializer_list_and_fluent_operations) {
  query q{
    {"page", "1"},
    {"tag", "first"}
  };

  q.append("tag", "second")
   .set("limit", "25")
   .set("page", "2");

  EXPECT_EQ(q.value("page"), "2");
  EXPECT_EQ(q.value("limit"), "25");

  // append сохраняет порядок добавления для одного имени
  auto tags = q.params("tag");
  ASSERT_EQ(tags.size(), 2);
  EXPECT_EQ(tags[0].value(), "first");
  EXPECT_EQ(tags[1].value(), "second");

  // set перезаписывает все дубликаты одним значением
  q.set("tag", "only");
  ASSERT_EQ(q.params("tag").size(), 1);
  EXPECT_EQ(q.value("tag"), "only");

  // erase удаляет параметр
  q.erase("tag").erase("nonexistent");
  EXPECT_TRUE(q.params("tag").empty());
  EXPECT_EQ(q.params().size(), 2);

  // clear очищает всё
  q.clear();
  EXPECT_TRUE(q.params().empty());
  EXPECT_FALSE(q.value("page").has_value());
}


TEST(query_test, materialize_from_view_and_lifetime_independence) {
  query q;
  {
    std::string temp_buffer = "user=alice&role=admin&role=dev";
    auto view = query_view::parse(temp_buffer);
    q = query(view);
    // Затираем временный буфер перед его разрушением
    std::ranges::fill(temp_buffer, 'X');
  }

  EXPECT_EQ(q.value("user"), "alice");
  auto roles = q.params("role");
  ASSERT_EQ(roles.size(), 2);
}


TEST(query_test, copy_and_move_semantics) {
  query original;
  original.set("key1", "value1").append("key2", "value2");

  // Копирование
  query copy = original;
  copy.set("key1", "modified");
  EXPECT_EQ(original.value("key1"), "value1");
  EXPECT_EQ(copy.value("key1"), "modified");

  // Перемещение
  query moved = std::move(copy);
  EXPECT_TRUE(copy.params().empty());
  EXPECT_EQ(moved.value("key1"), "modified");
  EXPECT_EQ(moved.value("key2"), "value2");

  // Перемещающее присваивание
  query assigned;
  assigned = std::move(moved);
  EXPECT_TRUE(moved.params().empty());
  EXPECT_EQ(assigned.value("key1"), "modified");
  EXPECT_EQ(assigned.value("key2"), "value2");
}
