#include <gtest/gtest.h>

import std;
import conserv.crypto;
import conserv.codec;

namespace sha256 = conserv::crypto::sha256;
namespace hex = conserv::codec::hex;


namespace {


std::string hash_hex(std::string_view text) {
  return hex::encode(sha256::compute(text));
}


std::string hash_hex(std::span<const std::byte> data) {
  return hex::encode(sha256::compute(data));
}


std::vector<std::byte> bytes_from_hex(std::string_view hex_str) {
  auto parsed = hex::decode(hex_str);
  EXPECT_TRUE(parsed.has_value()) << "битый hex в тесте: " << hex_str;
  return parsed.value_or(std::vector<std::byte>{});
}


std::vector<std::byte> pattern_bytes(std::size_t n) {
  std::vector<std::byte> out(n);
  for (std::size_t i = 0; i < n; ++i) {
    out[i] = static_cast<std::byte>((i * 37u + 11u) & 0xFFu);
  }
  return out;
}


std::string chunked_hash_hex(std::span<const std::byte> data, std::span<const std::size_t> chunk_sizes) {
  sha256::hasher h;
  std::size_t pos = 0;
  std::size_t step = 0;
  while (pos < data.size()) {
    const std::size_t len = std::min(chunk_sizes[step % chunk_sizes.size()],
                                     data.size() - pos);
    h.update(data.subspan(pos, len));
    pos += len;
    ++step;
  }
  return hex::encode(h.finalize());
}


struct known_answer {
  std::string_view message;
  std::string_view expected_hex;
};


} // namespace


TEST(sha256_hex, codec_sanity) {
  const std::array<std::uint8_t, 4> raw{0x00, 0x0f, 0xa5, 0xff};

  EXPECT_EQ(hex::encode(raw), "000fa5ff");

  const auto decoded = hex::decode("000Fa5FF");
  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(hex::encode(*decoded), "000fa5ff");

  const auto arr = hex::decode_array<4>("000fa5ff");
  ASSERT_TRUE(arr.has_value());
  EXPECT_EQ(*arr, raw);

  EXPECT_FALSE(hex::decode("abc").has_value()); // нечётная длина
  EXPECT_FALSE(hex::decode("zz").has_value()); // не hex-символы
  EXPECT_FALSE(hex::decode_array<4>("00").has_value()); // длина != N*2
}


TEST(sha256_known_answers, published_vectors) {
  const std::array<known_answer, 10> cases = {
    {
      {
        "",
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
      },
      {
        "a",
        "ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb"
      },
      {
        "abc",
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
      },
      {
        "hello world",
        "b94d27b9934d3e08a52e52d7da7dabfac484efe37a5380ee9088f7ace2efcde9"
      },
      {
        "message digest",
        "f7846f55cf23e14eebeab5b4e1550cad5b509e3348fbc4efa3a1413d393cb650"
      },
      {
        "abcdefghijklmnopqrstuvwxyz",
        "71c480df93d6ae2f1efad1447c66c9525e316218cf51fc8d9ed832f2daf18b73"
      },
      {
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789",
        "db4bfcbd4da0cd85a60c3c37d3fbd8805c77f15fc6b1fdfe614ee0a7c8fdb4c0"
      },
      // 56 байт — padding уезжает во второй блок
      {
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
      },
      // 112 байт — многоблочное сообщение
      {
        "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
        "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu",
        "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"
      },
      {
        "The quick brown fox jumps over the lazy dog",
        "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"
      },
    }
  };

  for (const auto& c : cases) {
    SCOPED_TRACE("message size = " + std::to_string(c.message.size()));
    EXPECT_EQ(hash_hex(c.message), c.expected_hex);
  }
}


TEST(sha256_known_answers, one_million_a) {
  const std::string million(1'000'000, 'a');
  EXPECT_EQ(hash_hex(million),
            "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}


TEST(sha256_streaming, incremental_matches_single_shot_for_all_lengths) {
  const std::array<std::size_t, 4> chunks{1, 7, 19, 64};

  for (std::size_t n = 0; n <= 200; ++n) {
    SCOPED_TRACE("length = " + std::to_string(n));
    const auto data = pattern_bytes(n);
    EXPECT_EQ(chunked_hash_hex(data, chunks), hash_hex(std::span<const std::byte>{data}));
  }
}


TEST(sha256_streaming, various_chunk_patterns) {
  const auto data = pattern_bytes(1000);
  const std::span<const std::byte> bytes{data};
  const std::string expected = hash_hex(bytes);

  const std::array<std::size_t, 1> one{1};
  const std::array<std::size_t, 1> exact{64};
  const std::array<std::size_t, 1> over{65};
  const std::array<std::size_t, 2> pair{63, 65};
  const std::array<std::size_t, 3> mixed{7, 64, 129};

  EXPECT_EQ(chunked_hash_hex(bytes, one), expected);
  EXPECT_EQ(chunked_hash_hex(bytes, exact), expected);
  EXPECT_EQ(chunked_hash_hex(bytes, over), expected);
  EXPECT_EQ(chunked_hash_hex(bytes, pair), expected);
  EXPECT_EQ(chunked_hash_hex(bytes, mixed), expected);
}


TEST(sha256_streaming, pseudo_random_chunking_large_input) {
  const auto data = pattern_bytes(1u << 20); // 1 MiB
  const std::span<const std::byte> bytes{data};

  sha256::hasher h;
  std::uint32_t rng = 0x12345678u;
  std::size_t pos = 0;
  while (pos < bytes.size()) {
    rng = rng * 1664525u + 1013904223u;
    const std::size_t len = std::min<std::size_t>(1 + (rng >> 24) % 257, bytes.size() - pos);
    h.update(bytes.subspan(pos, len));
    pos += len;
  }
  EXPECT_EQ(hex::encode(h.finalize()), hash_hex(bytes));
}


TEST(sha256_hasher, finalize_is_repeatable_and_non_destructive) {
  sha256::hasher h;
  h.update("abc");

  const std::string first = hex::encode(h.finalize());
  EXPECT_EQ(first, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(hex::encode(h.finalize()), first);
  EXPECT_EQ(hex::encode(h.finalize()), first);

  // finalize() не «закрыл» поток: можно продолжить update.
  h.update("def");
  EXPECT_EQ(hex::encode(h.finalize()), hash_hex("abcdef"));
}


TEST(sha256_hasher, reset_reuses_context) {
  sha256::hasher h;
  h.update(pattern_bytes(500));
  h.reset();
  h.update("abc");
  EXPECT_EQ(hex::encode(h.finalize()),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

  h.reset();
  EXPECT_EQ(hex::encode(h.finalize()),
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}


TEST(sha256_hasher, empty_updates_are_noop) {
  sha256::hasher h;
  h.update(std::string_view{});
  h.update(std::span<const std::byte>{});
  h.update("abc");
  h.update(std::string_view{});
  h.update(std::span<const std::byte>{});
  EXPECT_EQ(hex::encode(h.finalize()), hash_hex("abc"));
}


TEST(sha256_regressions, hash_depends_on_content_not_on_address) {
  const std::string a(300, 'x');
  const std::string b(300, 'x'); // тот же контент, другой адрес
  ASSERT_NE(a.data(), b.data());
  EXPECT_EQ(hash_hex(a), hash_hex(b));

  const std::string c(300, 'y'); // та же длина, другой контент
  EXPECT_NE(hash_hex(a), hash_hex(c));
}


TEST(sha256_regressions, subspan_offset_does_not_change_result) {
  const auto payload = pattern_bytes(200);
  std::vector<std::byte> buffer(payload.size() + 16);
  for (std::size_t off = 0; off <= 15; ++off) {
    SCOPED_TRACE("offset = " + std::to_string(off));
    std::fill(buffer.begin(), buffer.end(), std::byte{0xCD});
    std::copy(payload.begin(), payload.end(), buffer.begin() + static_cast<std::ptrdiff_t>(off));

    const std::span<const std::byte> slice{buffer.data() + off, payload.size()};
    EXPECT_EQ(hash_hex(slice), hash_hex(std::span<const std::byte>{payload}));
  }
}


TEST(sha256_regressions, binary_data_with_nul_and_high_bytes) {
  const auto data = bytes_from_hex("0001027f80feff00ff0061626300");
  const std::span<const std::byte> bytes{data};

  EXPECT_EQ(hash_hex(bytes), chunked_hash_hex(bytes, std::array<std::size_t, 2>{1, 3}));

  // string_view с встроенным нулём должен хешироваться целиком, а не до '\0'.
  const std::string_view with_nul{"a\0b", 3};
  EXPECT_EQ(hash_hex(with_nul), hash_hex(bytes_from_hex("610062")));
}


TEST(sha256_regressions, all_256_byte_values) {
  std::vector<std::byte> data(256);
  for (std::size_t i = 0; i < data.size(); ++i) {
    data[i] = static_cast<std::byte>(i);
  }
  const std::span<const std::byte> bytes{data};
  EXPECT_EQ(hash_hex(bytes), chunked_hash_hex(bytes, std::array<std::size_t, 3>{5, 64, 91}));
}
