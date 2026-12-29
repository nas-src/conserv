export module conserv:fixed_string;

import std;


namespace conserv {


/// @brief Строковый литерал времени компиляции для использования в шаблонных параметрах (NTTP).
///
/// Позволяет передавать имена параметров пути, query-строки и заголовков непосредственно
/// в шаблонные аргументы экстракторов (`path_param<int, "id">`).
///
/// @tparam N Размер символьного массива с учётом завершающего нуль-терминатора.
export
template <std::size_t N>
struct fixed_string {
  char data[N]{};

  constexpr fixed_string(const char (&str)[N]) noexcept {
    std::copy_n(str, N, data);
  }

  constexpr std::string_view view() const noexcept {
    return std::string_view(data, N - 1);
  }

  constexpr bool operator==(const fixed_string&) const noexcept = default;
};


} // namespace conserv
