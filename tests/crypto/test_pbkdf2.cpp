#include <gtest/gtest.h>

import std;
import conserv;
import conserv.codec;
import conserv.crypto;

namespace hex = conserv::codec::hex;
namespace pbkdf2 = conserv::crypto::pbkdf2;


TEST(pbkdf2_test, matches_hmac_sha256_test_vectors) {
  // Vector 1: P = "password", S = "salt", c = 1, dkLen = 32
  EXPECT_EQ(
    hex::encode(pbkdf2::sha256("password", "salt", 1, 32)),
    "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b"
  );

  // Vector 2: P = "password", S = "salt", c = 2, dkLen = 32
  EXPECT_EQ(
    hex::encode(pbkdf2::sha256("password", "salt", 2, 32)),
    "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43"
  );

  // Vector 3: P = "password", S = "salt", c = 4096, dkLen = 32
  EXPECT_EQ(
    hex::encode(pbkdf2::sha256("password", "salt", 4096, 32)),
    "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a"
  );

  // Vector 4: multi-block output (dkLen = 40 > 32 bytes)
  EXPECT_EQ(
    hex::encode(pbkdf2::sha256(
      "passwordPASSWORDpassword",
      "saltSALTsaltSALTsaltSALTsaltSALTsalt",
      4096,
      40
    )),
    "348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1c635518c7dac47e9"
  );
}


TEST(pbkdf2_test, binary_salt_overload_matches_string_salt_and_validates_args) {
  constexpr std::string_view salt = "somesalt";
  const auto from_bytes = pbkdf2::sha256("secret", std::as_bytes(std::span{salt}), 100);
  const auto from_str = pbkdf2::sha256("secret", salt, 100, 32);

  EXPECT_EQ(from_bytes, from_str);

  EXPECT_THROW(pbkdf2::sha256("pass", "salt", 0, 32), conserv::invalid_argument);
  EXPECT_THROW(pbkdf2::sha256("pass", "salt", 1, 0), conserv::invalid_argument);
}
