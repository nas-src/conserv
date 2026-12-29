export module conserv.crypto:pbkdf2;

import std;
import conserv;
import :sha256;
import :hmac;


namespace conserv::crypto::pbkdf2 {


/// @brief Выводит криптографический ключ произвольной длины `dk_len` методом PBKDF2 (RFC 8018 §5.2).
///
/// Использует конструкцию `HMAC<Hasher>` в качестве псевдослучайной функции (PRF).
/// Предварительно инициализирует контекст `hmac::hasher<Hasher>` паролем один раз,
/// избегая повторного хеширования ключа на каждой из `iterations` итераций.
///
/// @tparam Hasher Тип базового алгоритма хеширования (например, `sha256::hasher`).
/// @param password Срез байтов пароля.
/// @param salt Срез байтов криптографической соли.
/// @param iterations Количество итераций (`>= 1`).
/// @param dk_len Желаемая длина производного ключа в байтах (`>= 1`).
/// @return Вектор байтов производного ключа длиной `dk_len`.
/// @throws conserv::invalid_argument Если `iterations == 0` или `dk_len == 0`.
export
template <hmac::supported_hasher Hasher>
std::vector<std::byte> derive(
  std::span<const std::byte> password,
  std::span<const std::byte> salt,
  std::uint32_t iterations,
  std::size_t dk_len
) {
  if (iterations == 0) {
    throw invalid_argument("pbkdf2 iterations count must be greater than zero");
  }
  if (dk_len == 0) {
    throw invalid_argument("pbkdf2 derived key length must be greater than zero");
  }

  constexpr std::size_t h_len = Hasher::digest_size;
  const std::size_t block_count = (dk_len + h_len - 1) / h_len;

  std::vector<std::byte> derived;
  derived.reserve(block_count * h_len);

  // Предвычисляем ipad/opad для пароля один раз на весь вызов derive()
  const hmac::hasher<Hasher> base_prf(password);

  for (std::uint32_t block_idx = 1; block_idx <= static_cast<std::uint32_t>(block_count); ++block_idx) {
    // INT_32_BE(block_idx)
    const std::array<std::byte, 4> idx_be = {
      static_cast<std::byte>((block_idx >> 24) & 0xFFu),
      static_cast<std::byte>((block_idx >> 16) & 0xFFu),
      static_cast<std::byte>((block_idx >> 8) & 0xFFu),
      static_cast<std::byte>(block_idx & 0xFFu)
    };

    // U_1 = PRF(Password, Salt || INT_32_BE(i))
    auto prf = base_prf;
    prf.update(salt);
    prf.update(idx_be);
    auto u = prf.finalize();
    auto t = u;

    // U_2 .. U_c
    for (std::uint32_t iter = 1; iter < iterations; ++iter) {
      prf = base_prf;
      prf.update(std::as_bytes(std::span{u}));
      u = prf.finalize();

      for (std::size_t j = 0; j < h_len; ++j) {
        t[j] ^= u[j];
      }
    }

    const auto t_bytes = std::as_bytes(std::span{t});
    derived.insert(derived.end(), t_bytes.begin(), t_bytes.end());
  }

  derived.resize(dk_len);
  return derived;
}


/// @brief Выводит ключ методом `PBKDF2-HMAC-SHA256` для строковых пароля и соли.
export
inline std::vector<std::byte> sha256(
  std::string_view password,
  std::string_view salt,
  std::uint32_t iterations,
  std::size_t dk_len = sha256::hasher::digest_size
) {
  return derive<sha256::hasher>(
    std::as_bytes(std::span{password}),
    std::as_bytes(std::span{salt}),
    iterations,
    dk_len
  );
}


/// @brief Выводит ключ методом `PBKDF2-HMAC-SHA256` для строкового пароля и бинарной соли.
export
inline std::vector<std::byte> sha256(
  std::string_view password,
  std::span<const std::byte> salt,
  std::uint32_t iterations,
  std::size_t dk_len = sha256::hasher::digest_size
) {
  return derive<sha256::hasher>(
    std::as_bytes(std::span{password}),
    salt,
    iterations,
    dk_len
  );
}


} // namespace conserv::crypto::pbkdf2
