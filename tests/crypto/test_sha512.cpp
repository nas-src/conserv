#include <gtest/gtest.h>

import std;
import conserv.codec;
import conserv.crypto;

namespace hex    = conserv::codec::hex;
namespace sha512 = conserv::crypto::sha512;
namespace hmac   = conserv::crypto::hmac;


TEST(sha512_test, nist_test_vectors) {
  // 1. Пустая строка ""
  EXPECT_EQ(
    hex::encode(sha512::compute("")),
    "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce"
    "47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e"
  );

  // 2. "abc"
  EXPECT_EQ(
    hex::encode(sha512::compute("abc")),
    "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
    "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"
  );

  // 3. 112-байтное сообщение (ровно 896 бит — граничный случай добавления второго блока для padding)
  const std::string_view msg_896 =
    "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmno"
    "ijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
  EXPECT_EQ(
    hex::encode(sha512::compute(msg_896)),
    "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
    "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909"
  );
}


TEST(sha512_test, incremental_update_and_reset) {
  sha512::hasher h;
  h.update("abcdefghbcdefghicdefghijdefghijk");
  h.update("efghijklfghijklmghijklmnhijklmno");
  h.update("ijklmnopjklmnopqklmnopqrlmnopqrs");
  h.update("mnopqrstnopqrstu");

  // Повторный вызов finalize() не должен менять состояние
  const auto d1 = h.finalize();
  const auto d2 = h.finalize();
  EXPECT_EQ(d1, d2);
  EXPECT_EQ(
    hex::encode(d1),
    "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018"
    "501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909"
  );

  // Проверка reset()
  h.reset();
  h.update("abc");
  EXPECT_EQ(
    hex::encode(h.finalize()),
    "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
    "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"
  );
}


TEST(sha512_test, rfc4231_hmac_sha512_vectors) {
  // RFC 4231 Test Case 1: Key = 20 bytes of 0x0b, Data = "Hi There"
  const std::vector<std::byte> key1(20, std::byte{0x0b});
  const std::string_view data1 = "Hi There";
  EXPECT_EQ(
    hex::encode(hmac::sha512(key1, std::as_bytes(std::span{data1}))),
    "87aa7cdea5ef619d4ff0b4241a1d6cb02379f4e2ce4ec2787ad0b30545e17cde"
    "daa833b7d6b8a702038b274eaea3f4e4be9d914eeb61f1702e696c203a126854"
  );

  // RFC 4231 Test Case 2: Key = "Jefe", Data = "what do ya want for nothing?"
  EXPECT_EQ(
    hex::encode(hmac::sha512("Jefe", "what do ya want for nothing?")),
    "164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea250554"
    "9758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737"
  );

  // RFC 4231 Test Case 6: Ключ длиннее block_size (131 байт 0xaa > 128 байт)
  const std::vector<std::byte> long_key(131, std::byte{0xaa});
  const std::string_view data6 = "Test Using Larger Than Block-Size Key - Hash Key First";
  EXPECT_EQ(
    hex::encode(hmac::sha512(long_key, std::as_bytes(std::span{data6}))),
    "80b24263c7c1a3ebb71493c1dd7be8b49b46d1f41b4aeec1121b013783f8f352"
    "6b56d037e05f2598bd0fd2215d6a1e5295e64f73f63f0aec8b915a985d786598"
  );
}
