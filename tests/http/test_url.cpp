#include <gtest/gtest.h>

import std;
import conserv;
import conserv.http;

using conserv::http::url;
using conserv::http::url_view;


TEST(url_test, default_constructed_views_and_owning_url) {
  url_view empty_view;
  EXPECT_TRUE(empty_view.scheme().empty());
  EXPECT_TRUE(empty_view.userinfo().empty());
  EXPECT_TRUE(empty_view.host().empty());
  EXPECT_FALSE(empty_view.port().has_value());
  EXPECT_TRUE(empty_view.path().empty());
  EXPECT_TRUE(empty_view.query().params().empty());
  EXPECT_TRUE(empty_view.fragment().empty());
  EXPECT_TRUE(empty_view.is_relative());

  url empty_url;
  EXPECT_TRUE(empty_url.scheme().empty());
  EXPECT_TRUE(empty_url.host().empty());
  EXPECT_FALSE(empty_url.port().has_value());
  EXPECT_FALSE(empty_url.effective_port().has_value());
  EXPECT_EQ(empty_url.to_string(), "");
  EXPECT_EQ(empty_url.request_target(), "/");
}


TEST(url_test, parse_full_url_with_all_components) {
  const std::string raw ="https://user:pass@example.com:8443/v1/items?page=2&tag=cpp&tag=async#section-1";
  const auto view = url_view::parse(raw);

  EXPECT_FALSE(view.is_relative());
  EXPECT_EQ(view.scheme(), "https");
  EXPECT_EQ(view.userinfo(), "user:pass");
  EXPECT_EQ(view.host(), "example.com");
  EXPECT_EQ(view.port(), 8443);
  EXPECT_EQ(view.path(), "/v1/items");
  EXPECT_EQ(view.fragment(), "section-1");

  EXPECT_EQ(view.query().value("page"), "2");
  const auto tags = view.query().params("tag");
  ASSERT_EQ(tags.size(), 2u);
  EXPECT_EQ(tags[0].value(), "cpp");
  EXPECT_EQ(tags[1].value(), "async");
}


TEST(url_test, parse_minimal_full_url_without_path_or_port) {
  const std::string raw = "http://localhost";
  const auto view = url_view::parse(raw);

  EXPECT_FALSE(view.is_relative());
  EXPECT_EQ(view.scheme(), "http");
  EXPECT_TRUE(view.userinfo().empty());
  EXPECT_EQ(view.host(), "localhost");
  EXPECT_FALSE(view.port().has_value());
  EXPECT_TRUE(view.path().empty());
  EXPECT_TRUE(view.query().params().empty());
  EXPECT_TRUE(view.fragment().empty());
}


TEST(url_test, parse_ipv6_host_with_and_without_port) {
  {
    const std::string raw = "http://[::1]:8080/status?verbose=1";
    const auto view = url_view::parse(raw);
    EXPECT_EQ(view.scheme(), "http");
    EXPECT_EQ(view.host(), "::1");
    EXPECT_EQ(view.port(), 8080);
    EXPECT_EQ(view.path(), "/status");
    EXPECT_EQ(view.query().value("verbose"), "1");
  }

  {
    const std::string raw = "https://[2001:db8::1]/index.html";
    const auto view = url_view::parse(raw);
    EXPECT_EQ(view.scheme(), "https");
    EXPECT_EQ(view.host(), "2001:db8::1");
    EXPECT_FALSE(view.port().has_value());
    EXPECT_EQ(view.path(), "/index.html");
  }
}


TEST(url_test, parse_relative_http_request_target) {
  const auto view = url_view::parse("/api/v2/users?active=true&role=admin#frag");

  EXPECT_TRUE(view.is_relative());
  EXPECT_TRUE(view.scheme().empty());
  EXPECT_TRUE(view.userinfo().empty());
  EXPECT_TRUE(view.host().empty());
  EXPECT_FALSE(view.port().has_value());
  EXPECT_EQ(view.path(), "/api/v2/users");
  EXPECT_EQ(view.query().value("active"), "true");
  EXPECT_EQ(view.query().value("role"), "admin");
  EXPECT_EQ(view.fragment(), "frag");
}


TEST(url_test, delimiter_precedence_fragment_before_query_and_authority) {
  const std::string raw = "http://example.com/path?redirect=http://other@host/x#frag?a=1@b";
  const auto view = url_view::parse(raw);

  EXPECT_EQ(view.scheme(), "http");
  EXPECT_TRUE(view.userinfo().empty());
  EXPECT_EQ(view.host(), "example.com");
  EXPECT_EQ(view.path(), "/path");
  EXPECT_EQ(view.query().value("redirect"), "http://other@host/x");
  EXPECT_EQ(view.fragment(), "frag?a=1@b");
}


TEST(url_test, parse_invalid_urls_throw) {
  const auto p = [](std::string_view suffix) {
    return std::string("http://") + std::string(suffix);
  };

  // Пустой URL
  EXPECT_THROW(url_view::parse(""), conserv::invalid_argument);

  // Некорректная схема
  EXPECT_THROW(url_view::parse("://example.com"), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse("1http://example.com"), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse("ht tp://example.com"), conserv::invalid_argument);

  // Пустой authority или пустой хост
  EXPECT_THROW(url_view::parse(p("")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("/path")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("user@/path")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p(":8080/path")), conserv::invalid_argument);

  // Некорректный порт
  EXPECT_THROW(url_view::parse(p("example.com:")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("example.com:0")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("example.com:65536")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("example.com:abc")), conserv::invalid_argument);

  // Некорректный IPv6
  EXPECT_THROW(url_view::parse(p("[::1/path")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("[]/path")), conserv::invalid_argument);
  EXPECT_THROW(url_view::parse(p("[::1]extra/path")), conserv::invalid_argument);
}


TEST(url_test, owning_url_materialization_and_lifetime_independence) {
  url owned;
  {
    std::string temp = "https://admin@example.org:9000/orders?id=55#details";
    const auto view = url_view::parse(temp);
    owned = url(view);
  } // temp разрушен; проверяем, что owned владеет всеми строками

  EXPECT_EQ(owned.scheme(), "https");
  EXPECT_EQ(owned.userinfo(), "admin");
  EXPECT_EQ(owned.host(), "example.org");
  EXPECT_EQ(owned.port(), 9000);
  EXPECT_EQ(owned.effective_port(), 9000);
  EXPECT_EQ(owned.path(), "/orders");
  EXPECT_EQ(owned.query().value("id"), "55");
  EXPECT_EQ(owned.fragment(), "details");

  // Проверка копирования и перемещения
  url copied = owned;
  EXPECT_EQ(copied.to_string(), owned.to_string());

  url moved = std::move(copied);
  EXPECT_EQ(moved.host(), "example.org");
  EXPECT_EQ(moved.query().value("id"), "55");
}


TEST(url_test, effective_port_defaults_by_scheme) {
  EXPECT_EQ(url("http://example.com").effective_port(), 80);
  EXPECT_EQ(url("ws://example.com").effective_port(), 80);
  EXPECT_EQ(url("https://example.com").effective_port(), 443);
  EXPECT_EQ(url("wss://example.com").effective_port(), 443);

  // Явный порт перекрывает порт по умолчанию
  EXPECT_EQ(url("https://example.com:8443").effective_port(), 8443);

  // Неизвестная схема без явного порта
  EXPECT_FALSE(url("custom://example.com").effective_port().has_value());
}


TEST(url_test, builder_serialization_request_target_and_formatter) {
  url u;
  u.set_scheme("http")
   .set_userinfo("token")
   .set_host("127.0.0.1")
   .set_port(8080)
   .set_path("api/search") // Без ведущего '/' — должен нормализоваться при сборке
   .set_fragment("top");

  u.query().set("q", "c++23").set("page", "1");

  // query сортирует параметры по длине имени: "q" (1), затем "page" (4)
  const std::string expected_full ="http://token@127.0.0.1:8080/api/search?q=c++23&page=1#top";
  EXPECT_EQ(u.to_string(), expected_full);
  EXPECT_EQ(u.request_target(), "/api/search?q=c++23&page=1");
  EXPECT_EQ(std::format("{}", u), expected_full);

  // Сброс порта и проверка IPv6 при сериализации
  u.set_port(std::nullopt)
   .set_userinfo("")
   .set_host("::1")
   .set_fragment("");
  u.query().clear();

  EXPECT_EQ(u.to_string(), "http://[::1]/api/search");
  EXPECT_EQ(u.request_target(), "/api/search");

  // Проверка валидации схемы в set_scheme
  EXPECT_THROW(u.set_scheme("bad scheme"), conserv::invalid_argument);
}
