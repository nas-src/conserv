export module conserv.crypto:md5;

import std;


namespace conserv::crypto::md5 {


/// @brief 128-битный (16-байтный) дайджест алгоритма MD5 (RFC 1321).
export
using digest = std::array<std::uint8_t, 16>;


/// @brief Инкрементальный (потоковый) вычислитель хеша MD5 (RFC 1321).
///
/// Позволяет вычислять хеш порциями через последовательные вызовы `update(...)`
/// без предварительной склейки входных данных в один непрерывный буфер.
///
/// @note Алгоритм MD5 криптографически уязвим к коллизиям и предназначен только
///       для совместимости с устаревшими протоколами (например, `AuthenticationMD5Password`
///       в PostgreSQL) и вычисления некриптографических контрольных сумм.
export
class hasher {
public:
  /// @brief Размер одного обрабатываемого блока MD5 в байтах (512 бит).
  static constexpr std::size_t block_size = 64;

  /// @brief Размер итогового дайджеста в байтах (128 бит).
  static constexpr std::size_t digest_size = 16;

public:
  /// @brief Инициализирует контекст MD5 стандартными начальными константами.
  hasher() noexcept;

  /// @brief Сбрасывает состояние хешера в исходное для повторного использования.
  void reset() noexcept;

  /// @brief Добавляет произвольный срез байтов в вычисляемый хеш.
  /// @param data Входные байты.
  void update(std::span<const std::byte> data) noexcept;

  /// @brief Добавляет строковое представление в вычисляемый хеш.
  /// @param text Входная строка.
  void update(std::string_view text) noexcept;

  /// @brief Завершает вычисление хеша (добавляет padding и длину сообщения) и возвращает дайджест.
  /// @note Вызов не изменяет внутреннее состояние (можно продолжить `update` или вызвать `reset()`).
  digest finalize() const noexcept;

private:
  void process_block(const std::uint8_t* block) noexcept;

private:
  std::array<std::uint32_t, 4>         state_{};
  std::array<std::uint8_t, block_size> buffer_{};
  std::size_t                          buffer_len_ = 0;
  std::uint64_t                        total_bytes_ = 0;
};


/// @brief Вычисляет MD5 дайджест для среза байтов за один вызов.
/// @param data Входные байты.
/// @return 16-байтный массив `md5::digest`.
export
digest compute(std::span<const std::byte> data) noexcept;


/// @brief Вычисляет MD5 дайджест для строки за один вызов.
/// @param text Входная строка.
/// @return 16-байтный массив `md5::digest`.
export
inline digest compute(std::string_view text) noexcept {
  return compute(std::as_bytes(std::span{text}));
}


inline void hasher::update(std::string_view text) noexcept {
  update(std::as_bytes(std::span{text}));
}


} // namespace conserv::crypto::md5
