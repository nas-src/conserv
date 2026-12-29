export module conserv.io:ip_address;

import std;


namespace conserv::io {


/// @brief Представляет IPv4-адрес.
///
/// Инкапсулирует 4 октета IPv4-адреса и предоставляет методы для создания,
/// сравнения, а также преобразования между строковым, числовым и байтовым представлениями.
///
/// @note Тип является тривиально копируемым значением (`value type`) и поддерживает
/// полное лексикографическое сравнение через `operator<=>`.
///
/// @code
/// conserv::io::ip_address addr("192.168.1.10");
/// std::println("Address: {}", addr);
/// @endcode
export
class ip_address {
public:
  /// @brief Возвращает адрес для привязки ко всем сетевым интерфейсам (`0.0.0.0`).
  /// @return Экземпляр `ip_address` со значением `0.0.0.0`.
  static ip_address any() noexcept;

  /// @brief Возвращает адрес локальной петли (`127.0.0.1`).
  /// @return Экземпляр `ip_address` со значением `127.0.0.1`.
  static ip_address loopback() noexcept;

  /// @brief Возвращает широковещательный адрес (`255.255.255.255`).
  /// @return Экземпляр `ip_address` со значением `255.255.255.255`.
  static ip_address broadcast() noexcept;

  /// @brief Пытается разобрать IPv4-адрес из строки в точечно-десятичной нотации без выброса исключений.
  ///
  /// Ведущие нули в октетах (например, `"192.168.001.1"`) считаются ошибкой во избежание
  /// неоднозначности с восьмеричной системой счисления.
  ///
  /// @param str Строковое представление IPv4-адреса (например, `"127.0.0.1"`).
  /// @return Экземпляр `ip_address` при корректном формате строки или `std::nullopt`, если разбор не удался.
  static std::optional<ip_address> parse(std::string_view str) noexcept;

public:
  /// @brief Конструирует нулевой IPv4-адрес (`0.0.0.0`).
  ip_address() noexcept = default;

  /// @brief Конструирует IPv4-адрес из 32-битного целого числа в хостовом порядке байт (host byte order).
  /// @param addr 32-битное числовое представление адреса (например, `0x7F000001` для `127.0.0.1`).
  ip_address(std::uint32_t addr) noexcept;

  /// @brief Конструирует IPv4-адрес из массива четырёх октетов.
  /// @param octets Массив из 4 байт в сетевом порядке (от старшего октета к младшему).
  ip_address(const std::array<std::uint8_t, 4>& octets) noexcept;

  /// @brief Конструирует IPv4-адрес из строки в точечно-десятичной нотации (например, `"192.168.0.1"`).
  ///
  /// Ведущие нули в октетах (например, `"192.168.001.1"`) считаются ошибкой во избежание
  /// неоднозначности с восьмеричной системой счисления.
  ///
  /// @param str Строковое представление IPv4-адреса.
  /// @throws conserv::invalid_argument Если строка не является корректным IPv4-адресом.
  ip_address(std::string_view str);
  ip_address(const char* str);

  /// @brief Оператор трёхстороннего сравнения.
  auto operator<=>(const ip_address&) const noexcept = default;

  /// @brief Преобразует адрес в 32-битное целое число в хостовом порядке байт (host byte order).
  /// @return 32-битное целочисленное представление адреса (например, `0x7F000001` для `127.0.0.1`).
  std::uint32_t to_uint() const noexcept;

  /// @brief Возвращает внутренний массив октетов адреса.
  /// @return Константная ссылка на массив из 4 байт в сетевом порядке.
  const std::array<std::uint8_t, 4>& to_bytes() const noexcept;

  /// @brief Преобразует адрес в строку в точечно-десятичной нотации.
  /// @return Строка вида `"X.X.X.X"`.
  std::string to_string() const;

private:
  std::array<std::uint8_t, 4> octets_ = {0, 0, 0, 0};
};


} // namespace conserv::io


/// @brief Специализация `std::formatter` для форматирования `conserv::io::ip_address`.
///
/// Позволяет передавать `ip_address` напрямую в `std::format`, `std::print` и `std::println`.
export template <>
struct std::formatter<conserv::io::ip_address> {
  constexpr auto parse(std::format_parse_context& ctx) {
    return ctx.begin();
  }

  template <typename FormatContext>
  auto format(const conserv::io::ip_address& ip, FormatContext& ctx) const {
    const auto& octets = ip.to_bytes();
    return std::format_to(ctx.out(), "{}.{}.{}.{}", octets[0], octets[1], octets[2], octets[3]);
  }
};