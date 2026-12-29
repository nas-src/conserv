export module conserv:uuid;

import std;


namespace conserv {


/// @brief 128-битный универсальный уникальный идентификатор (UUID) по стандарту RFC 9562.
///
/// Является тривиально копируемым value-типом размером 16 байт. Поддерживает генерацию
/// криптостойких случайных идентификаторов версии 4 (`uuid::v4()`), сортируемых по времени
/// идентификаторов версии 7 (`uuid::v7()`), разбор из строки без исключений (`parse()`),
/// а также форматирование через `std::format` и хеширование через `std::hash`.
///
/// @code
/// auto id = conserv::uuid::v7();
/// std::string text = std::format("{}", id);
/// auto parsed = conserv::uuid::parse(text);
/// @endcode
export
class uuid {
public:
  /// @brief Размер UUID в байтах (128 бит).
  static constexpr std::size_t byte_size = 16;

  /// @brief Длина стандартного строкового представления с дефисами (`8-4-4-4-12`).
  static constexpr std::size_t string_size = 36;

  using bytes_type = std::array<std::uint8_t, byte_size>;

public:
  /// @brief Возвращает нулевой (nil) UUID.
  static uuid nil() noexcept;

  /// @brief Возвращает максимальный (omni) UUID (`ffffffff-ffff-ffff-ffff-ffffffffffff`).
  static uuid max() noexcept;

  /// @brief Генерирует случайный UUID версии 4 (RFC 9562 §5.4).
  static uuid v4();

  /// @brief Генерирует упорядоченный по времени UUID версии 7 (RFC 9562 §5.7).
  ///
  /// Содержит 48-битную метку времени Unix в миллисекундах в старших байтах,
  /// что обеспечивает естественную лексикографическую и побайтовую сортировку по времени создания.
  static uuid v7();

  /// @brief Разбирает UUID из строкового представления без выброса исключений.
  ///
  /// Поддерживает стандартный формат с дефисами (`"550e8400-e29b-41d4-a716-446655440000"`),
  /// компактный 32-символьный hex-формат без дефисов и формат в фигурных скобках `{...}`.
  /// Регистр шестнадцатеричных цифр не имеет значения.
  ///
  /// @param str Входная строка с представлением UUID.
  /// @return Экземпляр `uuid` при успешном разборе или `std::nullopt`, если формат некорректен.
  static std::optional<uuid> parse(std::string_view str) noexcept;

public:
  /// @brief Создаёт нулевой (nil) UUID (`00000000-0000-0000-0000-000000000000`).
  constexpr uuid() noexcept = default;

  /// @brief Создаёт UUID из массива 16 байт в сетевом порядке (big-endian).
  constexpr explicit uuid(const bytes_type& bytes) noexcept;

  /// @brief Оператор трёхстороннего сравнения.
  constexpr auto operator<=>(const uuid&) const noexcept = default;

  /// @brief Проверяет, является ли идентификатор нулевым (`nil`).
  constexpr bool is_nil() const noexcept;

  /// @brief Возвращает номер версии UUID (например, `4` или `7`), извлечённый из 7-го байта.
  constexpr std::uint8_t version() const noexcept;

  /// @brief Возвращает необработанные 16 байт UUID.
  constexpr const bytes_type& bytes() const noexcept;

  /// @brief Возвращает представление байтов UUID в виде `std::span<const std::byte, 16>`.
  constexpr std::span<const std::byte, byte_size> as_bytes() const noexcept;

  /// @brief Форматирует UUID в символьный буфер длиной не менее 36 байт в нижнем регистре (`8-4-4-4-12`).
  /// @param out Целевой буфер размером 36 символов.
  /// @return Итератор/указатель за последний записанный символ (`out.data() + 36`).
  char* format_to(std::span<char, string_size> out) const noexcept;

  /// @brief Возвращает стандартное 36-символьное строковое представление в нижнем регистре.
  std::string to_string() const;

private:
  bytes_type bytes_{};
};


inline constexpr uuid::uuid(const bytes_type& bytes) noexcept
  : bytes_(bytes) {
}


inline constexpr bool uuid::is_nil() const noexcept {
  for (std::uint8_t b : bytes_) {
    if (b != 0) {
      return false;
    }
  }
  return true;
}


inline constexpr std::uint8_t uuid::version() const noexcept {
  return static_cast<std::uint8_t>(bytes_[6] >> 4);
}


inline constexpr const uuid::bytes_type& uuid::bytes() const noexcept {
  return bytes_;
}


inline constexpr std::span<const std::byte, uuid::byte_size> uuid::as_bytes() const noexcept {
  return std::as_bytes(std::span<const std::uint8_t, byte_size>{bytes_});
}


} // namespace conserv


/// @brief Специализация `std::hash` для использования `conserv::uuid` в качестве ключа в `std::unordered_map`.
export
template <>
struct std::hash<conserv::uuid> {
  std::size_t operator()(const conserv::uuid& id) const noexcept {
    const auto& b = id.bytes();
    std::uint64_t lo = 0;
    std::uint64_t hi = 0;
    std::memcpy(&lo, b.data(), sizeof(lo));
    std::memcpy(&hi, b.data() + 8, sizeof(hi));
    // Смешивание двух 64-битных половин (MurmurHash3 finalizer)
    lo ^= hi + 0x9e3779b97f4a7c15ULL + (lo << 6) + (lo >> 2);
    return static_cast<std::size_t>(lo);
  }
};


/// @brief Специализация `std::formatter` для прямой подстановки `conserv::uuid` в `std::format` и `std::println`.
export
template <>
struct std::formatter<conserv::uuid, char> {
  constexpr auto parse(std::format_parse_context& ctx) {
    return ctx.begin();
  }

  template <typename FormatContext>
  auto format(const conserv::uuid& id, FormatContext& ctx) const {
    std::array<char, conserv::uuid::string_size> buf{};
    id.format_to(buf);
    return std::ranges::copy(buf, ctx.out()).out;
  }
};
