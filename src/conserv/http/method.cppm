export module conserv.http:method;

import std;


namespace conserv::http {


/// @brief Стандартные методы HTTP-запросов (RFC 9110 / RFC 5789).
export
enum class method : std::uint8_t {
  get = 0, ///< GET
  head,    ///< HEAD
  post,    ///< POST
  put,     ///< PUT
  delete_, ///< DELETE
  connect, ///< CONNECT
  options, ///< OPTIONS
  trace,   ///< TRACE
  patch,   ///< PATCH

  count_
};


} // namespace conserv::http


/// @brief Специализация `std::formatter` для форматирования `conserv::http::method`.
///
/// Позволяет передавать `method` напрямую в `std::format`, `std::print` и `std::println`.
export
template <>
struct std::formatter<conserv::http::method> : std::formatter<std::string_view> {
  template <typename FormatContext>
  auto format(conserv::http::method m, FormatContext& ctx) const {
    using conserv::http::method;
    constexpr std::array<std::string_view, static_cast<std::size_t>(method::count_)> names = {{
      "GET",
      "HEAD",
      "POST",
      "PUT",
      "DELETE",
      "CONNECT",
      "OPTIONS",
      "TRACE",
      "PATCH"
    }};

    const auto idx = static_cast<std::size_t>(m);
    const auto str = (idx < names.size()) ? names[idx] : std::string_view{};
    return std::formatter<std::string_view>::format(str, ctx);
  }
};
