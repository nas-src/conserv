export module conserv.http:version;

import std;


namespace conserv::http {


/// @brief Версия протокола HTTP (RFC 9110 / RFC 9112).
export
enum class version : std::uint8_t {
  http_1_0 = 0, ///< HTTP/1.0
  http_1_1,     ///< HTTP/1.1

  count_
};


} // namespace conserv::http


/// @brief Специализация `std::formatter` для форматирования `conserv::http::version`.
export
template <>
struct std::formatter<conserv::http::version> : std::formatter<std::string_view> {
  template <typename FormatContext>
  auto format(conserv::http::version v, FormatContext& ctx) const {
    using conserv::http::version;
    constexpr std::array<std::string_view, static_cast<std::size_t>(version::count_)> names = {{
      "HTTP/1.0",
      "HTTP/1.1"
    }};

    const auto idx = static_cast<std::size_t>(v);
    const auto str = (idx < names.size()) ? names[idx] : std::string_view{"HTTP/1.1"};
    return std::formatter<std::string_view>::format(str, ctx);
  }
};
