#include <gtest/gtest.h>

import std;
import conserv.codec;

namespace hex = conserv::codec::hex;


TEST(codec_hex_test, encodes_bytes_and_uint8_spans) {
  const std::array<std::uint8_t, 6> sample = {0x00, 0x0f, 0x42, 0x9a, 0xde, 0xff};
  EXPECT_EQ(hex::encode(sample), "000f429adeff");

  const auto byte_span = std::as_bytes(std::span{sample});
  EXPECT_EQ(hex::encode(byte_span), "000f429adeff");

  EXPECT_EQ(hex::encode(std::span<const std::byte>{}), "");
  EXPECT_EQ(hex::encode(std::span<const std::uint8_t>{}), "");
}


TEST(codec_hex_test, decodes_lowercase_and_uppercase_strings) {
  const auto empty = hex::decode("");
  ASSERT_TRUE(empty.has_value());
  EXPECT_TRUE(empty->empty());

  const auto decoded = hex::decode("000F429aDEff");
  ASSERT_TRUE(decoded.has_value());
  ASSERT_EQ(decoded->size(), 6u);

  const std::array<std::uint8_t, 6> expected = {0x00, 0x0f, 0x42, 0x9a, 0xde, 0xff};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    EXPECT_EQ(std::to_integer<std::uint8_t>((*decoded)[i]), expected[i]);
  }
}


TEST(codec_hex_test, decodes_fixed_size_arrays_including_constexpr) {
  constexpr auto compile_time = hex::decode_array<4>("deadbeef");
  static_assert(compile_time.has_value());
  static_assert((*compile_time)[0] == 0xde);
  static_assert((*compile_time)[1] == 0xad);
  static_assert((*compile_time)[2] == 0xbe);
  static_assert((*compile_time)[3] == 0xef);

  const auto runtime = hex::decode_array<4>("DEADBEEF");
  ASSERT_TRUE(runtime.has_value());
  EXPECT_EQ(*runtime, *compile_time);

  constexpr auto empty_arr = hex::decode_array<0>("");
  static_assert(empty_arr.has_value());
}


TEST(codec_hex_test, rejects_invalid_inputs) {
  EXPECT_FALSE(hex::decode("abc").has_value());        // Нечётная длина
  EXPECT_FALSE(hex::decode("00zz").has_value());       // Недопустимый символ
  EXPECT_FALSE(hex::decode("00 11").has_value());      // Пробел
  EXPECT_FALSE(hex::decode("0x1234").has_value());     // Префикс 0x не поддерживается

  EXPECT_FALSE(hex::decode_array<4>("001122").has_value());     // Короче ожидаемого
  EXPECT_FALSE(hex::decode_array<4>("0011223344").has_value()); // Длиннее ожидаемого
  EXPECT_FALSE(hex::decode_array<4>("001122zz").has_value());   // Невалидный символ
}
