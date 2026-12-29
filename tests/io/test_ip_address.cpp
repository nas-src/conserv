#include <gtest/gtest.h>

import conserv.io;
import std;

using conserv::io::ip_address;


TEST(ip_address_test, default_constructor_is_any) {
  ip_address addr;
  EXPECT_EQ(addr, ip_address::any());
  EXPECT_EQ(addr.to_string(), "0.0.0.0");
  EXPECT_EQ(addr.to_uint(), 0u);
  EXPECT_EQ(addr.to_bytes(), (std::array<std::uint8_t, 4>{0, 0, 0, 0}));
}


TEST(ip_address_test, factory_methods) {
  EXPECT_EQ(ip_address::any().to_string(), "0.0.0.0");
  EXPECT_EQ(ip_address::loopback().to_string(), "127.0.0.1");
  EXPECT_EQ(ip_address::broadcast().to_string(), "255.255.255.255");
}


TEST(ip_address_test, construct_from_octets) {
  std::array<std::uint8_t, 4> octets{192, 168, 1, 42};
  ip_address addr(octets);

  EXPECT_EQ(addr.to_bytes(), octets);
  EXPECT_EQ(addr.to_string(), "192.168.1.42");
}


TEST(ip_address_test, construct_from_uint) {
  // 192.168.1.10 -> 0xC0A8010A в хостовом порядке байт (host byte order)
  constexpr std::uint32_t host_addr = 0xC0A8010Au;

  ip_address addr(host_addr);

  EXPECT_EQ(addr.to_string(), "192.168.1.10");
  EXPECT_EQ(addr.to_uint(), host_addr);
  EXPECT_EQ(addr, ip_address({192, 168, 1, 10}));
}


TEST(ip_address_test, construct_from_valid_string) {
  EXPECT_EQ(ip_address("0.0.0.0"), ip_address::any());
  EXPECT_EQ(ip_address("127.0.0.1"), ip_address::loopback());
  EXPECT_EQ(ip_address("255.255.255.255"), ip_address::broadcast());
  EXPECT_EQ(ip_address("10.0.20.254").to_bytes(), (std::array<std::uint8_t, 4>{10, 0, 20, 254}));
}


TEST(ip_address_test, construct_from_invalid_string_throws) {
  // Пустая строка и превышение длины (> 15 символов)
  EXPECT_THROW(ip_address(""), std::invalid_argument);
  EXPECT_THROW(ip_address("192.168.100.1000"), std::invalid_argument);
  EXPECT_THROW(ip_address("255.255.255.255.1"), std::invalid_argument);

  // Неверное количество октетов и пустые октеты
  EXPECT_THROW(ip_address("127.0.0"), std::invalid_argument);
  EXPECT_THROW(ip_address("127.0.0.1.1"), std::invalid_argument);
  EXPECT_THROW(ip_address("127..0.1"), std::invalid_argument);
  EXPECT_THROW(ip_address(".127.0.0.1"), std::invalid_argument);
  EXPECT_THROW(ip_address("127.0.0.1."), std::invalid_argument);

  // Ведущие нули
  EXPECT_THROW(ip_address("192.168.01.1"), std::invalid_argument);
  EXPECT_THROW(ip_address("192.168.00.1"), std::invalid_argument);
  EXPECT_THROW(ip_address("00.0.0.0"), std::invalid_argument);

  // Выход за диапазон [0, 255] и отрицательные числа
  EXPECT_THROW(ip_address("256.0.0.1"), std::invalid_argument);
  EXPECT_THROW(ip_address("192.168.1.999"), std::invalid_argument);
  EXPECT_THROW(ip_address("-1.0.0.1"), std::invalid_argument);

  // Посторонние символы и пробелы
  EXPECT_THROW(ip_address("192.168.1.a"), std::invalid_argument);
  EXPECT_THROW(ip_address(" 192.168.1.1"), std::invalid_argument);
  EXPECT_THROW(ip_address("192.168.1.1 "), std::invalid_argument);
  EXPECT_THROW(ip_address("192.168.1.1:80"), std::invalid_argument);
}


TEST(ip_address_test, comparison_operators) {
  ip_address a("10.0.0.1");
  ip_address b("10.0.0.2");
  ip_address c("10.0.1.0");
  ip_address d("192.168.0.1");

  EXPECT_EQ(a, ip_address({10, 0, 0, 1}));
  EXPECT_NE(a, b);
  EXPECT_LT(a, b);
  EXPECT_LT(b, c);
  EXPECT_LT(c, d);
  EXPECT_GT(d, a);
  EXPECT_LE(a, b);
  EXPECT_GE(d, c);
}


TEST(ip_address_test, std_formatter) {
  ip_address addr({172, 16, 254, 1});
  EXPECT_EQ(std::format("{}", addr), "172.16.254.1");
  EXPECT_EQ(std::format("Host: {}", addr), "Host: 172.16.254.1");
}
