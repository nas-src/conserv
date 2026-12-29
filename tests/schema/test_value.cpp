#include <gtest/gtest.h>

import std;
import conserv;
import conserv.schema;

namespace schema = conserv::schema;
using schema::value;
using schema::array;
using schema::object;


namespace {


struct webhook_payload {
  std::string event_type;
  value       payload;
  value       metadata{};

  friend bool operator==(const webhook_payload&, const webhook_payload&) = default;
};


} // namespace


template <>
struct conserv::schema::descriptor<webhook_payload> {
  static constexpr auto fields = std::make_tuple(
    field("event_type", &webhook_payload::event_type),
    field("payload",    &webhook_payload::payload),
    field("metadata",   &webhook_payload::metadata, default_value | skip_if_null)
  );
};


TEST(schema_value_test, construction_and_type_checks) {
  value v_null;
  EXPECT_TRUE(v_null.is_null());
  EXPECT_EQ(v_null.size(), 0u);

  value v_bool{true};
  EXPECT_TRUE(v_bool.is_bool());
  EXPECT_TRUE(v_bool.as<bool>());

  value v_int{-42};
  EXPECT_TRUE(v_int.is_int());
  EXPECT_TRUE(v_int.is_number());
  EXPECT_EQ(v_int.as<int>(), -42);
  EXPECT_DOUBLE_EQ(v_int.as<double>(), -42.0);
  EXPECT_THROW((void)v_int.as<unsigned int>(), schema::type_mismatch_error);

  value v_uint{100u};
  EXPECT_TRUE(v_uint.is_uint());
  EXPECT_TRUE(v_uint.is_number());
  EXPECT_EQ(v_uint.as<std::uint64_t>(), 100u);
  EXPECT_EQ(v_uint.as<int>(), 100);

  value v_float{3.14};
  EXPECT_TRUE(v_float.is_float());
  EXPECT_TRUE(v_float.is_number());
  EXPECT_DOUBLE_EQ(v_float.as<double>(), 3.14);

  // Сужающие приведения не должны молча обрезать значение
  EXPECT_EQ(v_uint.as<std::uint8_t>(), 100u);
  EXPECT_THROW((void)value{300}.as<std::uint8_t>(), schema::type_mismatch_error);
  EXPECT_THROW((void)value{200}.as<std::int8_t>(), schema::type_mismatch_error);
  EXPECT_THROW((void)value{-1}.as<std::uint32_t>(), schema::type_mismatch_error);
  EXPECT_EQ(value{std::uint64_t{300}}.as<std::int16_t>(), 300);
  EXPECT_THROW(
    (void)value{std::numeric_limits<std::uint64_t>::max()}.as<std::int64_t>(),
    schema::type_mismatch_error
  );

  value v_str{"hello"};
  EXPECT_TRUE(v_str.is_string());
  EXPECT_EQ(v_str.size(), 5u);
  EXPECT_EQ(v_str.as<std::string_view>(), "hello");
  EXPECT_NE(v_str.get_if<std::string>(), nullptr);
  EXPECT_EQ(v_str.get_if<std::int64_t>(), nullptr);
}


TEST(schema_value_test, object_and_array_mutation_and_lookup) {
  value doc;
  EXPECT_TRUE(doc.is_null());

  // Автоматическое превращение null в object при записи по ключу
  doc["user"]["name"] = "Alice";
  doc["user"]["age"] = 30;
  doc["tags"] = array{"cpp23", "async", 42};

  EXPECT_TRUE(doc.is_object());
  EXPECT_TRUE(doc.contains("user"));
  EXPECT_FALSE(doc.contains("missing"));
  EXPECT_EQ(doc.size(), 2u);

  // Чтение по const-ссылке
  const value& cdoc = doc;
  EXPECT_EQ(cdoc["user"]["name"].as<std::string_view>(), "Alice");
  EXPECT_EQ(cdoc["user"]["age"].as<int>(), 30);
  EXPECT_TRUE(cdoc["user"]["unknown_key"].is_null());
  EXPECT_TRUE(cdoc["unknown_root"]["nested"].is_null());

  // Доступ к массиву по индексу и проверка границ
  EXPECT_TRUE(cdoc["tags"].is_array());
  EXPECT_EQ(cdoc["tags"].size(), 3u);
  EXPECT_EQ(cdoc["tags"][0].as<std::string_view>(), "cpp23");
  EXPECT_EQ(cdoc["tags"][2].as<int>(), 42);
  EXPECT_THROW((void)cdoc["tags"][99], conserv::out_of_range);
  EXPECT_THROW((void)cdoc["user"][0], schema::type_mismatch_error);
}


TEST(schema_value_test, json_and_yaml_roundtrip_with_hybrid_dto) {
  const std::string_view raw_json = R"({
    "event_type": "order.paid",
    "payload": {
      "amount": 199.5,
      "paid": true,
      "items": [
        {"sku": "BOOK-1", "qty": 2},
        {"sku": "PEN-9", "qty": 5}
      ],
      "note": null
    }
  })";

  const auto dto = schema::json::decode<webhook_payload>(raw_json);
  EXPECT_EQ(dto.event_type, "order.paid");
  EXPECT_TRUE(dto.metadata.is_null());
  EXPECT_TRUE(dto.payload.is_object());
  EXPECT_DOUBLE_EQ(dto.payload["amount"].as<double>(), 199.5);
  EXPECT_TRUE(dto.payload["paid"].as<bool>());
  EXPECT_EQ(dto.payload["items"][1]["sku"].as<std::string_view>(), "PEN-9");
  EXPECT_EQ(dto.payload["items"][1]["qty"].as<int>(), 5);
  EXPECT_TRUE(dto.payload["note"].is_null());

  // Обратная сериализация в JSON и YAML и повторный разбор
  const std::string encoded_json = schema::json::encode(dto);
  const auto decoded_from_json = schema::json::decode<webhook_payload>(encoded_json);
  EXPECT_EQ(decoded_from_json, dto);

  const std::string encoded_yaml = schema::yaml::encode(dto);
  const auto decoded_from_yaml = schema::yaml::decode<webhook_payload>(encoded_yaml);
  EXPECT_EQ(decoded_from_yaml, dto);
}


TEST(schema_value_test, async_streaming_roundtrip_and_depth_limit) {
  conserv::event_loop loop;
  std::exception_ptr test_err;

  auto coro = [&]() -> conserv::task {
    try {
      value complex_doc;
      complex_doc["nested"]["flag"] = false;
      complex_doc["nested"]["list"] = array{1, 2, 3, "four"};

      std::string out_buf;
      schema::json::writer writer(out_buf);
      co_await schema::serialize_to(writer, complex_doc);

      schema::json::reader reader(out_buf);
      const value restored = co_await schema::deserialize_from<value>(reader);
      EXPECT_EQ(restored, complex_doc);

      // Проверка защиты от превышения max_recursion_depth
      value deep = "leaf";
      for (std::size_t d = 0; d <= schema::max_recursion_depth + 2; ++d) {
        value wrapper;
        wrapper["child"] = std::move(deep);
        deep = std::move(wrapper);
      }
      EXPECT_THROW((void)schema::json::encode(deep), schema::schema_error);
    } catch (...) {
      test_err = std::current_exception();
    }
    loop.stop();
  };

  loop.spawn(coro());
  loop.run();

  if (test_err) {
    std::rethrow_exception(test_err);
  }
}
