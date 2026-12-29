module conserv.codec;

import std;
import :hex;


namespace conserv::codec::hex {


std::string encode(std::span<const std::byte> data) {
  constexpr char k_hex_digits[] = "0123456789abcdef";
  std::string out;
  out.resize(data.size() * 2);

  for (std::size_t i = 0; i < data.size(); ++i) {
    const auto b = std::to_integer<std::uint8_t>(data[i]);
    out[i * 2 + 0] = k_hex_digits[(b >> 4) & 0x0Fu];
    out[i * 2 + 1] = k_hex_digits[b & 0x0Fu];
  }

  return out;
}


std::optional<std::vector<std::byte>> decode(std::string_view hex_str) noexcept {
  if (hex_str.size() % 2 != 0) {
    return std::nullopt;
  }

  const std::size_t byte_len = hex_str.size() / 2;
  std::vector<std::byte> out(byte_len);

  for (std::size_t i = 0; i < byte_len; ++i) {
    const int hi = detail::decode_hex_nibble(hex_str[i * 2 + 0]);
    const int lo = detail::decode_hex_nibble(hex_str[i * 2 + 1]);

    if (hi < 0 || lo < 0) {
      return std::nullopt;
    }

    out[i] = static_cast<std::byte>((hi << 4) | lo);
  }

  return out;
}


} // namespace conserv::codec::hex
