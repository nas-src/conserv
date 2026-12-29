module conserv.io;

import std;
import conserv;
import :ip_address;


namespace conserv::io {
namespace {


std::optional<std::array<std::uint8_t, 4>> try_parse(std::string_view str) noexcept {
  if (str.size() > 15) {
    return std::nullopt;
  }

  std::array<std::uint8_t, 4> octets;
  std::size_t index = 0;

  for (auto part : str | std::views::split('.')) {
    if (index >= 4) {
      return std::nullopt;
    }

    std::string_view token{part};
    if (token.empty()) {
      return std::nullopt;
    }

    if (token.size() > 1 && token.front() == '0') {
      return std::nullopt;
    }

    std::uint8_t value{};
    const auto* end = token.data() + token.size();
    auto [ptr, ec] = std::from_chars(token.data(), end, value);

    if (ec != std::errc{} || ptr != end) {
      return std::nullopt;
    }

    octets[index++] = value;
  }

  if (index != 4) {
    return std::nullopt;
  }

  return octets;
}


} // namespace


ip_address ip_address::any() noexcept {
  return ip_address({0, 0, 0, 0});
}


ip_address ip_address::loopback() noexcept {
  return ip_address({127, 0, 0, 1});
}


ip_address ip_address::broadcast() noexcept {
  return ip_address({255, 255, 255, 255});
}


std::optional<ip_address> ip_address::parse(std::string_view str) noexcept {
  if (auto octets = try_parse(str)) {
    return ip_address(*octets);
  }
  return std::nullopt;
}


ip_address::ip_address(std::uint32_t addr) noexcept {
  if constexpr (std::endian::native == std::endian::little) {
    addr = std::byteswap(addr);
  }
  octets_ = std::bit_cast<std::array<std::uint8_t, 4>>(addr);
}


ip_address::ip_address(const std::array<std::uint8_t, 4>& octets) noexcept
  : octets_(octets) {
}


ip_address::ip_address(std::string_view str) {
  if (auto octets = try_parse(str)) {
    octets_ = *octets;
  } else {
    throw invalid_argument("invalid argument");
  }
}


ip_address::ip_address(const char* str)
  : ip_address(std::string_view(str)) {
}


std::uint32_t ip_address::to_uint() const noexcept {
  auto value = std::bit_cast<std::uint32_t>(octets_);
  if constexpr (std::endian::native == std::endian::little) {
    value = std::byteswap(value);
  }
  return value;
}


const std::array<std::uint8_t, 4>& ip_address::to_bytes() const noexcept {
  return octets_;
}


std::string ip_address::to_string() const {
  return std::format("{}.{}.{}.{}", octets_[0], octets_[1], octets_[2], octets_[3]);
}


} // namespace conserv::io