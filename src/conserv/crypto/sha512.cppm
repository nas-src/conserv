export module conserv.crypto:sha512;

import std;


namespace conserv::crypto::sha512 {


/// @brief 512-битный (64-байтный) дайджест алгоритма SHA-512 (FIPS 180-4).
export
using digest = std::array<std::uint8_t, 64>;


/// @brief Инкрементальный (потоковый) вычислитель хеша SHA-512 (FIPS 180-4).
///
/// Позволяет вычислять хеш порциями через последовательные вызовы `update(...)`
/// без предварительной склейки входных данных в один непрерывный буфер.
///
/// @code
/// conserv::crypto::sha512::hasher hasher;
/// hasher.update("header.");
/// hasher.update(payload_bytes);
/// auto digest = hasher.finalize();
/// @endcode
export
class hasher {
public:
  /// @brief Размер одного обрабатываемого блока SHA-512 в байтах (1024 бита).
  static constexpr std::size_t block_size = 128;

  /// @brief Размер итогового дайджеста в байтах (512 бит).
  static constexpr std::size_t digest_size = 64;

public:
  /// @brief Инициализирует контекст SHA-512 стандартными начальными константами.
  hasher() noexcept;

  /// @brief Сбрасывает состояние хешера в исходное для повторного использования.
  void reset() noexcept;

  /// @brief Добавляет произвольный срез байтов в вычисляемый хеш.
  /// @param data Входные байты.
  void update(std::span<const std::byte> data) noexcept;

  /// @brief Добавляет строковое представление в вычисляемый хеш.
  /// @param text Входная строка.
  void update(std::string_view text) noexcept {
    update(std::as_bytes(std::span{text}));
  }

  /// @brief Завершает вычисление хеша (добавляет padding и 128-битную длину сообщения) и возвращает дайджест.
  /// @note Вызов не изменяет внутреннее состояние (можно продолжить `update` или вызвать `reset()`).
  digest finalize() const noexcept;

private:
  void process_block(const std::uint8_t* block) noexcept;

private:
  std::array<std::uint64_t, 8>          state_{};
  std::array<std::uint8_t, block_size>  buffer_{};
  std::size_t                           buffer_len_ = 0;
  std::uint64_t                         total_bytes_lo_ = 0;
  std::uint64_t                         total_bytes_hi_ = 0;
};


/// @brief Вычисляет SHA-512 дайджест для среза байтов за один вызов.
/// @param data Входные байты.
/// @return 64-байтный массив `sha512::digest`.
export
digest compute(std::span<const std::byte> data) noexcept;


/// @brief Вычисляет SHA-512 дайджест для строки за один вызов.
/// @param text Входная строка.
/// @return 64-байтный массив `sha512::digest`.
export
inline digest compute(std::string_view text) noexcept {
  return compute(std::as_bytes(std::span{text}));
}


} // namespace conserv::crypto::sha512
