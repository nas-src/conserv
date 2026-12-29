#include <gtest/gtest.h>

import std;
import conserv.codec;
import conserv.crypto;

namespace hex = conserv::codec::hex;
namespace hmac = conserv::crypto::hmac;
namespace sha256 = conserv::crypto::sha256;


TEST(hmac_test, matches_rfc4231_sha256_test_vectors) {
  // RFC 4231 Test Case 1: 20-byte key of 0x0b, data = "Hi There"
  {
    const auto key = *hex::decode("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
    constexpr std::string_view data = "Hi There";
    const auto mac = hmac::sha256(key, std::as_bytes(std::span{data}));
    EXPECT_EQ(
      hex::encode(mac),
      "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"
    );
  }

  // RFC 4231 Test Case 2: key = "Jefe", data = "what do ya want for nothing?"
  {
    const auto mac = hmac::sha256("Jefe", "what do ya want for nothing?");
    EXPECT_EQ(
      hex::encode(mac),
      "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"
    );
  }

  // RFC 4231 Test Case 6: ключ длиннее размера блока (> 64 байт — 131 байт 0xaa)
  {
    const std::vector<std::byte> long_key(131, std::byte{0xaa});
    constexpr std::string_view data = "Test Using Larger Than Block-Size Key - Hash Key First";
    const auto mac = hmac::sha256(long_key, std::as_bytes(std::span{data}));
    EXPECT_EQ(
      hex::encode(mac),
      "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"
    );
  }
}


TEST(hmac_test, incremental_hasher_matches_single_shot_and_supports_reset) {
  hmac::hasher<sha256::hasher> mac("Jefe");
  mac.update("what do ya ");
  mac.update("want for ");
  mac.update("nothing?");

  const auto expected = hmac::sha256("Jefe", "what do ya want for nothing?");
  EXPECT_EQ(mac.finalize(), expected);
  EXPECT_EQ(mac.finalize(), expected);

  mac.reset();
  mac.update("what do ya want for nothing?");
  EXPECT_EQ(mac.finalize(), expected);
}
