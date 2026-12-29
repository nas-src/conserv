export module conserv.crypto:hmac;

import std;
import :sha256;
import :sha512;
import :md5;


namespace conserv::crypto::hmac {


/// @brief Концепт потокового хешера, совместимого с конструкцией HMAC (RFC 2104).
export
template <typename Hasher>
concept supported_hasher =
  std::default_initializable<Hasher> &&
  requires(Hasher& h, const Hasher& ch, std::span<const std::byte> data) {
    { Hasher::block_size } -> std::convertible_to<std::size_t>;
    { Hasher::digest_size } -> std::convertible_to<std::size_t>;
    { h.update(data) } noexcept;
    { ch.finalize() } noexcept;
  };


/// @brief Обобщённый инкрементальный вычислитель кода аутентичности сообщений HMAC (RFC 2104).
///
/// Работает поверх любого потокового хешера `Hasher` (например, `sha256::hasher` или `md5::hasher`).
///
/// @tparam Hasher Тип базового алгоритма хеширования.
///
/// @code
/// conserv::crypto::hmac::hasher<conserv::crypto::sha256::hasher> mac("secret-key");
/// mac.update("payload-part-1");
/// mac.update("payload-part-2");
/// auto tag = mac.finalize();
/// @endcode
export
template <supported_hasher Hasher>
class hasher {
public:
  using digest = decltype(std::declval<const Hasher&>().finalize());

  static constexpr std::size_t block_size = Hasher::block_size;
  static constexpr std::size_t digest_size = Hasher::digest_size;

public:
  /// @brief Инициализирует контекст HMAC секретным ключом произвольной длины.
  /// @param key Срез байтов секретного ключа.
  explicit hasher(std::span<const std::byte> key) noexcept {
    init(key);
  }

  /// @brief Инициализирует контекст HMAC строковым секретным ключом.
  /// @param key Строка секретного ключа.
  explicit hasher(std::string_view key) noexcept {
    init(std::as_bytes(std::span{key}));
  }

  /// @brief Сбрасывает состояние накопленного сообщения, сохраняя предварительно подготовленный ключ.
  void reset() noexcept {
    inner_ = initial_inner_;
  }

  /// @brief Добавляет очередную порцию байтов сообщения в HMAC.
  void update(std::span<const std::byte> data) noexcept {
    inner_.update(data);
  }

  /// @brief Добавляет строковый фрагмент сообщения в HMAC.
  void update(std::string_view text) noexcept {
    inner_.update(std::as_bytes(std::span{text}));
  }

  /// @brief Завершает вычисление HMAC и возвращает итоговый код аутентичности сообщения.
  /// @note Вызов является `const` и не разрушает состояние объекта.
  digest finalize() const noexcept {
    const auto inner_digest = inner_.finalize();
    Hasher outer = initial_outer_;
    outer.update(std::as_bytes(std::span{inner_digest}));
    return outer.finalize();
  }

private:
  void init(std::span<const std::byte> key) noexcept {
    std::array<std::uint8_t, block_size> key_block{};

    if (key.size() > block_size) {
      Hasher key_hasher;
      key_hasher.update(key);
      const auto hashed_key = key_hasher.finalize();
      std::memcpy(key_block.data(), hashed_key.data(), hashed_key.size());
    } else if (!key.empty()) {
      std::memcpy(key_block.data(), key.data(), key.size());
    }

    std::array<std::byte, block_size> ipad{};
    std::array<std::byte, block_size> opad{};
    for (std::size_t i = 0; i < block_size; ++i) {
      ipad[i] = static_cast<std::byte>(key_block[i] ^ 0x36u);
      opad[i] = static_cast<std::byte>(key_block[i] ^ 0x5Cu);
    }

    initial_inner_.update(ipad);
    initial_outer_.update(opad);
    inner_ = initial_inner_;
  }

private:
  Hasher initial_inner_{};
  Hasher initial_outer_{};
  Hasher inner_{};
};


/// @brief Вычисляет HMAC за один вызов для произвольного хешера `Hasher`.
export
template <supported_hasher Hasher>
auto compute(std::span<const std::byte> key, std::span<const std::byte> data) noexcept {
  hasher<Hasher> mac(key);
  mac.update(data);
  return mac.finalize();
}


/// @brief Вычисляет HMAC за один вызов для строковых ключа и данных.
export
template <supported_hasher Hasher>
auto compute(std::string_view key, std::string_view data) noexcept {
  return compute<Hasher>(std::as_bytes(std::span{key}), std::as_bytes(std::span{data}));
}


/// @brief Вычисляет HMAC-SHA-256 за один вызов.
export
inline sha256::digest sha256(std::span<const std::byte> key, std::span<const std::byte> data) noexcept {
  return compute<sha256::hasher>(key, data);
}


/// @brief Вычисляет HMAC-SHA-256 для строковых ключа и данных.
export
inline sha256::digest sha256(std::string_view key, std::string_view data) noexcept {
  return compute<sha256::hasher>(key, data);
}


/// @brief Вычисляет HMAC-SHA-512 за один вызов (используется для JWT HS512).
export
inline sha512::digest sha512(std::span<const std::byte> key, std::span<const std::byte> data) noexcept {
  return compute<sha512::hasher>(key, data);
}


/// @brief Вычисляет HMAC-SHA-512 для строковых ключа и данных (используется для JWT HS512).
export
inline sha512::digest sha512(std::string_view key, std::string_view data) noexcept {
  return compute<sha512::hasher>(key, data);
}


/// @brief Вычисляет HMAC-MD5 за один вызов.
export
inline md5::digest md5(std::span<const std::byte> key, std::span<const std::byte> data) noexcept {
  return compute<md5::hasher>(key, data);
}


/// @brief Вычисляет HMAC-MD5 для строковых ключа и данных.
export
inline md5::digest md5(std::string_view key, std::string_view data) noexcept {
  return compute<md5::hasher>(key, data);
}


} // namespace conserv::crypto::hmac
