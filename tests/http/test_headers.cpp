#include <gtest/gtest.h>

import std;
import conserv.http;

using conserv::http::header_field;
using conserv::http::headers;
using conserv::http::headers_view;
using conserv::http::known_header;


namespace {


std::span<const std::byte> as_bytes(std::string_view sv) noexcept {
  return std::as_bytes(std::span{sv.data(), sv.size()});
}


TEST(header_field_test, known_header_construction) {
  header_field f{known_header::content_type, "application/json"};

  EXPECT_EQ(f.known(), known_header::content_type);
  EXPECT_EQ(f.name(), "Content-Type");
  EXPECT_EQ(f.value(), "application/json");
}


TEST(header_field_test, string_construction_auto_detects_known_case_insensitive) {
  header_field f{"cOnTeNt-LeNgTh", "42"};

  EXPECT_EQ(f.known(), known_header::content_length);
  EXPECT_EQ(f.name(), "cOnTeNt-LeNgTh");
  EXPECT_EQ(f.value(), "42");
}


TEST(header_field_test, unknown_header_construction) {
  header_field f{"X-Custom-Header", "secret"};

  EXPECT_EQ(f.known(), std::nullopt);
  EXPECT_EQ(f.name(), "X-Custom-Header");
  EXPECT_EQ(f.value(), "secret");
}


TEST(headers_view_test, parse_valid_request_headers) {
  constexpr std::string_view raw =
      "Host: example.com\r\n"
      "User-Agent:   conserv/1.0\t \r\n"
      "Content-Type: text/plain; charset=utf-8\r\n"
      "X-Trace-Id: abc-123\r\n"
      "\r\n"
      "body_data_ignored";

  auto parsed = headers_view::parse(as_bytes(raw));
  ASSERT_TRUE(parsed.has_value());

  const auto& hv = *parsed;
  EXPECT_EQ(hv.fields().size(), 4u);

  EXPECT_EQ(hv.value(known_header::host), "example.com");
  EXPECT_EQ(hv.value("HOST"), "example.com");
  EXPECT_EQ(hv.value(known_header::user_agent), "conserv/1.0");
  EXPECT_EQ(hv.value("content-type"), "text/plain; charset=utf-8");
  EXPECT_EQ(hv.value("x-trace-id"), "abc-123");
  EXPECT_EQ(hv.value(known_header::authorization), std::nullopt);
  EXPECT_EQ(hv.value("X-Missing"), std::nullopt);
}


TEST(headers_view_test, parse_preserves_duplicate_order) {
  constexpr std::string_view raw =
      "Set-Cookie: session=111; HttpOnly\r\n"
      "Host: example.com\r\n"
      "set-cookie: theme=dark\r\n"
      "SET-COOKIE: lang=ru\r\n"
      "\r\n";

  auto parsed = headers_view::parse(as_bytes(raw));
  ASSERT_TRUE(parsed.has_value());

  const auto cookies = parsed->fields(known_header::set_cookie);
  ASSERT_EQ(cookies.size(), 3u);
  EXPECT_EQ(cookies[0].value(), "session=111; HttpOnly");
  EXPECT_EQ(cookies[1].value(), "theme=dark");
  EXPECT_EQ(cookies[2].value(), "lang=ru");

  EXPECT_EQ(parsed->value("Set-Cookie"), "session=111; HttpOnly");
}


TEST(headers_view_test, parse_empty_buffer) {
  auto parsed = headers_view::parse(as_bytes("\r\n"));
  ASSERT_TRUE(parsed.has_value());
  EXPECT_TRUE(parsed->fields().empty());
}


TEST(headers_view_test, parse_rejects_invalid_syntax) {
  // Нет двоеточия
  EXPECT_FALSE(headers_view::parse(as_bytes("InvalidHeaderWithoutColon\r\n\r\n")).has_value());

  // Пустое имя заголовка
  EXPECT_FALSE(headers_view::parse(as_bytes(": value\r\n\r\n")).has_value());

  // Пробел или табуляция перед двоеточием (запрещено RFC 9110)
  EXPECT_FALSE(headers_view::parse(as_bytes("Content-Length : 10\r\n\r\n")).has_value());
  EXPECT_FALSE(headers_view::parse(as_bytes("Host\t: example.com\r\n\r\n")).has_value());
}


TEST(headers_test, initializer_list_and_lookup) {
  headers h{
      {"Host", "api.conserv.local"},
      {"X-Request-ID", "999"}
  };

  EXPECT_EQ(h.fields().size(), 2u);
  EXPECT_EQ(h.value(known_header::host), "api.conserv.local");
  EXPECT_EQ(h.value("x-request-id"), "999");
}


TEST(headers_test, set_replaces_and_removes_duplicates) {
  headers h;
  h.append(known_header::set_cookie, "a=1");
  h.append("set-cookie", "b=2");
  h.append("X-Custom", "v1");
  h.append("x-custom", "v2");

  ASSERT_EQ(h.fields(known_header::set_cookie).size(), 2u);
  ASSERT_EQ(h.fields("X-Custom").size(), 2u);

  h.set(known_header::set_cookie, "only=one");
  const auto cookies = h.fields(known_header::set_cookie);
  ASSERT_EQ(cookies.size(), 1u);
  EXPECT_EQ(cookies[0].value(), "only=one");

  h.set("X-CUSTOM", "single_val");
  const auto custom = h.fields("x-custom");
  ASSERT_EQ(custom.size(), 1u);
  EXPECT_EQ(custom[0].value(), "single_val");
}


TEST(headers_test, erase_and_clear) {
  headers h{
    {"Accept", "text/html"},
    {"Accept", "application/json"},
    {"Host", "example.com"},
    {"X-Temp", "123"}
  };

  h.erase(known_header::accept)
   .erase(known_header::accept)
   .erase("x-temp");

  EXPECT_EQ(h.value(known_header::accept), std::nullopt);
  EXPECT_EQ(h.value("x-temp"), std::nullopt);
  EXPECT_EQ(h.fields().size(), 1u);

  h.clear();
  EXPECT_TRUE(h.fields().empty());
  EXPECT_EQ(h.value(known_header::host), std::nullopt);
}


TEST(headers_test, materialize_from_headers_view_outlives_source_buffer) {
  headers owned;
  {
    std::string dynamic_buffer =
        "Host: https://example.com\r\n"
        "X-Dynamic-Key: dynamic-value\r\n"
        "\r\n";

    auto view = headers_view::parse(as_bytes(dynamic_buffer));
    ASSERT_TRUE(view.has_value());

    owned = headers{*view};
  }

  EXPECT_EQ(owned.value(known_header::host), "https://example.com");
  EXPECT_EQ(owned.value("X-Dynamic-Key"), "dynamic-value");
}


TEST(headers_test, copy_and_move_semantics_own_memory_independently) {
  headers original;
  {
    std::string temp_name  = "X-Ephemeral-Name";
    std::string temp_value = "ephemeral-value";
    original.set(temp_name, temp_value);
  }

  // Копирование
  headers copy = original;
  original.clear();

  EXPECT_EQ(copy.value("x-ephemeral-name"), "ephemeral-value");

  // Перемещение
  headers moved = std::move(copy);
  EXPECT_EQ(moved.value("X-Ephemeral-Name"), "ephemeral-value");
}


} // namespace
