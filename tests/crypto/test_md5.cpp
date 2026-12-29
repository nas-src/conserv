#include <gtest/gtest.h>

import std;
import conserv.codec;
import conserv.crypto;

namespace hex = conserv::codec::hex;
namespace md5 = conserv::crypto::md5;


TEST(md5_test, matches_rfc1321_test_vectors) {
  EXPECT_EQ(hex::encode(md5::compute("")), "d41d8cd98f00b204e9800998ecf8427e");
  EXPECT_EQ(hex::encode(md5::compute("a")), "0cc175b9c0f1b6a831c399e269772661");
  EXPECT_EQ(hex::encode(md5::compute("abc")), "900150983cd24fb0d6963f7d28e17f72");
  EXPECT_EQ(hex::encode(md5::compute("message digest")), "f96b697d7cb7938d525a2f31aaf161d0");
  EXPECT_EQ(
    hex::encode(md5::compute("abcdefghijklmnopqrstuvwxyz")),
    "c3fcd3d76192e4007dfb496cca67e13b"
  );
  EXPECT_EQ(
    hex::encode(md5::compute("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789")),
    "d174ab98d277d9f5a5611c2c9f419d9f"
  );
  EXPECT_EQ(
    hex::encode(md5::compute(
      "12345678901234567890123456789012345678901234567890123456789012345678901234567890"
    )),
    "57edf4a22be3c955ac49da2e2107b67a"
  );
}


TEST(md5_test, incremental_hasher_matches_single_shot_and_supports_reset) {
  constexpr std::string_view full =
    "The quick brown fox jumps over the lazy dog. "
    "Spanning multiple 64-byte MD5 blocks for streaming verification!";

  const auto expected = md5::compute(full);

  md5::hasher h;
  const std::array<std::size_t, 4> chunks = {1, 5, 17, 64};
  std::size_t pos = 0;
  std::size_t step = 0;

  while (pos < full.size()) {
    const std::size_t len = std::min(chunks[step % chunks.size()], full.size() - pos);
    h.update(full.substr(pos, len));
    pos += len;
    ++step;
  }

  EXPECT_EQ(h.finalize(), expected);
  EXPECT_EQ(h.finalize(), expected);

  h.reset();
  h.update("abc");
  EXPECT_EQ(hex::encode(h.finalize()), "900150983cd24fb0d6963f7d28e17f72");
}
