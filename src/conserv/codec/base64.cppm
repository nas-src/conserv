export module conserv.codec:base64;

import std;
import conserv;


namespace conserv::codec::base64 {


/// @brief Кодирует срез байтов в стандартную строку Base64 (RFC 4648 §4, символы `+` и `/`, с добивкой `=`).
/// @param data Входной буфер байтов.
/// @return Закодированная строка Base64.
export
std::string encode(std::span<const std::byte> data);


/// @brief Кодирует срез беззнаковых байтов (`uint8_t`) в стандартную строку Base64.
export
inline std::string encode(std::span<const std::uint8_t> data) {
  return encode(std::as_bytes(data));
}


/// @brief Кодирует строковое представление в стандартную строку Base64.
export
inline std::string encode(std::string_view text) {
  return encode(std::as_bytes(std::span{text}));
}


/// @brief Декодирует стандартную строку Base64 (RFC 4648 §4) без выброса исключений.
///
/// Требует корректной длины, кратной 4, и валидной добивки символами `=`.
///
/// @param encoded Входная строка Base64.
/// @return Декодированный вектор байтов или `std::nullopt` при ошибке формата.
export
std::optional<std::vector<std::byte>> decode(std::string_view encoded) noexcept;


/// @brief Кодирует срез байтов в URL-безопасную строку Base64URL (RFC 4648 §5, символы `-` и `_`).
/// @param data Входной буфер байтов.
/// @param pad Добавлять ли завершающие символы выравнивания `=` (по умолчанию `false`, как в JWT).
/// @return Закодированная строка Base64URL.
export
std::string encode_url(std::span<const std::byte> data, bool pad = false);


/// @brief Кодирует срез беззнаковых байтов (`uint8_t`) в строку Base64URL.
export
inline std::string encode_url(std::span<const std::uint8_t> data, bool pad = false) {
  return encode_url(std::as_bytes(data), pad);
}


/// @brief Кодирует строковое представление в строку Base64URL.
export
inline std::string encode_url(std::string_view text, bool pad = false) {
  return encode_url(std::as_bytes(std::span{text}), pad);
}


/// @brief Декодирует строку Base64URL (RFC 4648 §5) как с добивкой `=`, так и без неё.
/// @param encoded Входная строка Base64URL.
/// @return Декодированный вектор байтов или `std::nullopt` при ошибке формата.
export
std::optional<std::vector<std::byte>> decode_url(std::string_view encoded) noexcept;


/// @brief Инкрементальный (потоковый) кодировщик Base64 и Base64URL.
///
/// Буферизует некратный 3 байтам хвост между последовательными вызовами `update(...)`
/// и формирует завершающие символы (включая `=`, если `pad == true`) при вызове `finalize()`.
///
/// @code
/// conserv::codec::base64::encoder enc;
/// std::string out = enc.update("Hello, ");
/// out += enc.update("world!");
/// out += enc.finalize();
/// @endcode
export
class encoder {
public:
  /// @brief Создаёт потоковый кодировщик Base64.
  /// @param url_safe Использовать URL-безопасный алфавит (`-` и `_` вместо `+` и `/`).
  /// @param pad Добавлять ли завершающую добивку `=` при вызове `finalize()`.
  explicit encoder(bool url_safe = false, bool pad = true) noexcept;

  /// @brief Кодирует очередную порцию байтов и возвращает готовый фрагмент Base64-строки.
  std::string update(std::span<const std::byte> data);

  /// @brief Кодирует очередную порцию беззнаковых байтов (`uint8_t`).
  std::string update(std::span<const std::uint8_t> data);

  /// @brief Кодирует очередную строковую порцию данных.
  std::string update(std::string_view text);

  /// @brief Завершает кодирование, обрабатывая оставшиеся 1–2 байта и добавляя padding (если включён).
  /// @note Сбрасывает внутренний буфер остатка, позволяя переиспользовать объект для нового потока.
  std::string finalize();

  /// @brief Сбрасывает внутреннее состояние кодировщика без формирования выходных данных.
  void reset() noexcept;

private:
  std::array<std::byte, 2> tail_{};
  std::size_t              tail_len_ = 0;
  bool                     url_safe_ = false;
  bool                     pad_ = true;
};


/// @brief Инкрементальный (потоковый) декодировщик Base64 и Base64URL.
///
/// Позволяет декодировать данные произвольными фрагментами через последовательные вызовы
/// `update(...)` с проверкой корректности в конце потока методом `finalize()`.
///
/// @code
/// conserv::codec::base64::decoder dec;
/// auto part1 = dec.update("SGVsbG8");
/// auto part2 = dec.update("sIHdvcmxkIQ==");
/// auto tail  = dec.finalize();
/// @endcode
export
class decoder {
public:
  /// @brief Создаёт потоковый декодировщик Base64.
  /// @param url_safe Ожидать URL-безопасный алфавит (`-` и `_`, допускающий отсутствие `=`).
  explicit decoder(bool url_safe = false) noexcept
    : url_safe_(url_safe) {
  }

  /// @brief Декодирует очередную порцию символов Base64.
  /// @param encoded Очередной фрагмент закодированной строки.
  /// @return Декодированные байты из полных 4-символьных блоков.
  /// @throws conserv::invalid_argument При недопустимых символах или данных после завершающего `=`.
  std::vector<std::byte> update(std::string_view encoded);

  /// @brief Завершает декодирование, обрабатывая допустимый остаток Base64URL (без `=`) и проверяя целостность.
  /// @return Оставшиеся байты (для unpadded Base64URL) или пустой вектор.
  /// @throws conserv::invalid_argument Если поток оборвался на неполном блоке.
  std::vector<std::byte> finalize();

  /// @brief Сбрасывает внутреннее состояние декодировщика в исходное.
  void reset() noexcept {
    tail_len_ = 0;
    seen_padding_ = false;
  }

private:
  std::array<char, 4> tail_{};
  std::size_t         tail_len_ = 0;
  bool                url_safe_ = false;
  bool                seen_padding_ = false;
};


} // namespace conserv::codec::base64
