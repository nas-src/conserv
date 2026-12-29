#include <gtest/gtest.h>

import std;
import conserv;
import conserv.codec;

namespace base64 = conserv::codec::base64;


namespace {

std::string as_string(std::span<const std::byte> bytes) {
  return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

} // namespace


TEST(codec_base64_test, matches_rfc4648_test_vectors) {
  EXPECT_EQ(base64::encode(""), "");
  EXPECT_EQ(base64::encode("f"), "Zg==");
  EXPECT_EQ(base64::encode("fo"), "Zm8=");
  EXPECT_EQ(base64::encode("foo"), "Zm9v");
  EXPECT_EQ(base64::encode("foob"), "Zm9vYg==");
  EXPECT_EQ(base64::encode("fooba"), "Zm9vYmE=");
  EXPECT_EQ(base64::encode("foobar"), "Zm9vYmFy");

  const std::array<std::string_view, 7> vectors = {
    "", "f", "fo", "foo", "foob", "fooba", "foobar"
  };

  for (std::string_view v : vectors) {
    const std::string encoded = base64::encode(v);
    const auto decoded = base64::decode(encoded);
    ASSERT_TRUE(decoded.has_value()) << "Failed to decode: " << encoded;
    EXPECT_EQ(as_string(*decoded), v);
  }
}


TEST(codec_base64_test, supports_url_safe_alphabet_with_and_without_padding) {
  // 0xfb, 0xef, 0xff -> 111110 111110 111111 111111 -> "++//" в Base64 и "--__" в Base64URL
  const std::array<std::uint8_t, 3> binary = {0xfb, 0xef, 0xff};

  EXPECT_EQ(base64::encode(binary), "++//");
  EXPECT_EQ(base64::encode_url(binary, false), "--__");
  EXPECT_EQ(base64::encode_url(binary, true), "--__");

  EXPECT_EQ(base64::encode_url("f", false), "Zg");
  EXPECT_EQ(base64::encode_url("f", true), "Zg==");
  EXPECT_EQ(base64::encode_url("fo", false), "Zm8");
  EXPECT_EQ(base64::encode_url("fo", true), "Zm8=");

  const auto d_unpadded = base64::decode_url("Zg");
  const auto d_padded = base64::decode_url("Zg==");
  ASSERT_TRUE(d_unpadded.has_value());
  ASSERT_TRUE(d_padded.has_value());
  EXPECT_EQ(as_string(*d_unpadded), "f");
  EXPECT_EQ(as_string(*d_padded), "f");
}


TEST(codec_base64_test, rejects_malformed_inputs) {
  EXPECT_FALSE(base64::decode("Zg").has_value());
  EXPECT_FALSE(base64::decode("Zg=").has_value());
  EXPECT_FALSE(base64::decode("Z===").has_value());
  EXPECT_FALSE(base64::decode("Zm=v").has_value());
  EXPECT_FALSE(base64::decode("--__").has_value());

  EXPECT_FALSE(base64::decode_url("Z").has_value());
  EXPECT_FALSE(base64::decode_url("Zg=").has_value());
  EXPECT_FALSE(base64::decode_url("++//").has_value());
}


TEST(codec_base64_test, streaming_encoder_and_decoder_handle_arbitrary_chunks) {
  constexpr std::string_view payload =
    "The quick brown fox jumps over the lazy dog! 1234567890 @#$%^&*()";

  // 1. Потоковое кодирование мелкими некратными 3 кусками (1, 2, 4, 5 байт)
  base64::encoder enc;
  std::string streamed_encoded;
  const std::array<std::size_t, 4> enc_steps = {1, 2, 4, 5};
  std::size_t pos = 0;
  std::size_t step = 0;

  while (pos < payload.size()) {
    const std::size_t len = std::min(enc_steps[step % enc_steps.size()], payload.size() - pos);
    streamed_encoded += enc.update(payload.substr(pos, len));
    pos += len;
    ++step;
  }
  streamed_encoded += enc.finalize();

  EXPECT_EQ(streamed_encoded, base64::encode(payload));

  // 2. Потоковое декодирование мелкими некратными 4 кусками (1, 3, 2, 5 символов)
  base64::decoder dec;
  std::vector<std::byte> streamed_decoded;
  const std::array<std::size_t, 4> dec_steps = {1, 3, 2, 5};
  pos = 0;
  step = 0;

  while (pos < streamed_encoded.size()) {
    const std::size_t len = std::min(dec_steps[step % dec_steps.size()], streamed_encoded.size() - pos);
    auto chunk = dec.update(std::string_view{streamed_encoded}.substr(pos, len));
    streamed_decoded.insert(streamed_decoded.end(), chunk.begin(), chunk.end());
    pos += len;
    ++step;
  }
  auto tail = dec.finalize();
  streamed_decoded.insert(streamed_decoded.end(), tail.begin(), tail.end());

  EXPECT_EQ(as_string(streamed_decoded), payload);
}


TEST(codec_base64_test, streaming_url_encoder_and_decoder_work_without_padding) {
  constexpr std::string_view payload = "jwt.header.payload_with_unpadded_url_encoding";

  base64::encoder enc(/*url_safe=*/true, /*pad=*/false);
  std::string encoded = enc.update(payload.substr(0, 7));
  encoded += enc.update(payload.substr(7));
  encoded += enc.finalize();

  EXPECT_EQ(encoded, base64::encode_url(payload, false));
  EXPECT_EQ(encoded.find('='), std::string::npos);

  base64::decoder dec(/*url_safe=*/true);
  auto out = dec.update(encoded.substr(0, 10));
  auto out2 = dec.update(encoded.substr(10));
  auto tail = dec.finalize();

  out.insert(out.end(), out2.begin(), out2.end());
  out.insert(out.end(), tail.begin(), tail.end());

  EXPECT_EQ(as_string(out), payload);
}


TEST(codec_base64_test, streaming_decoder_throws_on_corrupted_or_truncated_stream) {
  // Оборванный поток (не кратный 4 для стандартного Base64)
  {
    base64::decoder dec;
    EXPECT_NO_THROW(dec.update("Zm8"));
    EXPECT_THROW(dec.finalize(), conserv::invalid_argument);
  }

  // Лишние данные после padding '='
  {
    base64::decoder dec;
    EXPECT_NO_THROW(dec.update("Zg=="));
    EXPECT_THROW(dec.update("AAAA"), conserv::invalid_argument);
  }

  // Невалидный символ в чанке
  {
    base64::decoder dec;
    EXPECT_THROW(dec.update("Zm$v"), conserv::invalid_argument);
  }
}
