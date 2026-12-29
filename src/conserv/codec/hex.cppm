export module conserv.codec:hex;

import std;

namespace conserv::codec::hex {
namespace detail {


constexpr int decode_hex_nibble(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}


} // namespace detail


/// @brief Кодирует срез байтов в шестнадцатеричную строку в нижнем регистре.
/// @param data Входной буфер байтов.
/// @return Строка длиной `data.size() * 2` символов (`0-9`, `a-f`).
export
std::string encode(std::span<const std::byte> data);


/// @brief Кодирует срез беззнаковых байтов (`uint8_t`) в шестнадцатеричную строку в нижнем регистре.
/// @param data Входной буфер байтов (например, `sha256::digest` или `std::span<const std::uint8_t>`).
/// @return Строка длиной `data.size() * 2` символов (`0-9`, `a-f`).
export
inline std::string encode(std::span<const std::uint8_t> data) {
  return encode(std::as_bytes(data));
}


/// @brief Декодирует шестнадцатеричную строку в вектор байтов без выброса исключений.
///
/// Принимает символы в верхнем и нижнем регистре (`0-9`, `a-f`, `A-F`).
/// Длина входной строки должна быть чётной.
///
/// @param hex_str Входная шестнадцатеричная строка.
/// @return Вектор байтов `std::vector<std::byte>` при успешном разборе или `std::nullopt`,
///         если строка имеет нечётную длину или содержит недопустимые символы.
export
std::optional<std::vector<std::byte>> decode(std::string_view hex_str) noexcept;


/// @brief Декодирует шестнадцатеричную строку в фиксированный массив байтов размера `N`.
///
/// Полезно для разбора дайджестов фиксированной длины (например, `decode_array<32>(str)`).
///
/// @tparam N Ожидаемое количество байтов (длина `hex_str` должна быть равна `N * 2`).
/// @param hex_str Входная шестнадцатеричная строка.
/// @return Массив `std::array<std::uint8_t, N>` или `std::nullopt` при ошибке формата или длины.
export
template <std::size_t N>
constexpr std::optional<std::array<std::uint8_t, N>> decode_array(std::string_view hex_str) noexcept {
  if (hex_str.size() != N * 2) {
    return std::nullopt;
  }

  std::array<std::uint8_t, N> out{};
  for (std::size_t i = 0; i < N; ++i) {
    const int hi = detail::decode_hex_nibble(hex_str[i * 2]);
    const int lo = detail::decode_hex_nibble(hex_str[i * 2 + 1]);
    if (hi < 0 || lo < 0) {
      return std::nullopt;
    }
    out[i] = static_cast<std::uint8_t>((hi << 4) | lo);
  }

  return out;
}


} // namespace conserv::codec::hex
