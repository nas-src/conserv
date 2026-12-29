export module conserv:type_traits;

import std;
import :awaitable;


namespace conserv {


/// @brief Проверяет, является ли тип `T` специализацией шаблона `Template`.
export
template <typename T, template <typename...> typename Template>
struct is_specialization : std::false_type {};

export
template <template <typename...> typename Template, typename... Args>
struct is_specialization<Template<Args...>, Template> : std::true_type {};

export
template <typename T, template <typename...> typename Template>
inline constexpr bool is_specialization_v = is_specialization<std::remove_cvref_t<T>, Template>::value;


/// @brief Проверяет, является ли тип `T` (после снятия cv-квалификаторов и ссылок) экземпляром `conserv::awaitable`.
export
template <typename T>
struct is_awaitable : std::bool_constant<is_specialization_v<T, awaitable>> {};

export
template <typename T>
inline constexpr bool is_awaitable_v = is_awaitable<T>::value;


/// @brief Извлекает внутренний тип результата `U` из `conserv::awaitable<U>` (либо возвращает сам тип `T`).
export
template <typename T>
struct unwrap_awaitable {
  using type = T;
};

export
template <typename T>
struct unwrap_awaitable<awaitable<T>> {
  using type = T;
};

export
template <typename T>
using unwrap_awaitable_t = typename unwrap_awaitable<std::remove_cvref_t<T>>::type;


/// @brief Извлекает возвращаемый тип и кортеж типов аргументов из произвольного вызываемого объекта.
export
template <typename Fn>
struct callable_traits : callable_traits<decltype(&std::remove_cvref_t<Fn>::operator())> {};

export
template <typename R, typename... Args>
struct callable_traits<R(*)(Args...)> {
  using return_type = R;
  using args_tuple  = std::tuple<Args...>;
};

export
template <typename R, typename... Args>
struct callable_traits<R(*)(Args...) noexcept> {
  using return_type = R;
  using args_tuple  = std::tuple<Args...>;
};

export
template <typename C, typename R, typename... Args>
struct callable_traits<R(C::*)(Args...)> {
  using return_type = R;
  using args_tuple  = std::tuple<Args...>;
};

export
template <typename C, typename R, typename... Args>
struct callable_traits<R(C::*)(Args...) const> {
  using return_type = R;
  using args_tuple  = std::tuple<Args...>;
};

export
template <typename C, typename R, typename... Args>
struct callable_traits<R(C::*)(Args...) noexcept> {
  using return_type = R;
  using args_tuple  = std::tuple<Args...>;
};

export
template <typename C, typename R, typename... Args>
struct callable_traits<R(C::*)(Args...) const noexcept> {
  using return_type = R;
  using args_tuple  = std::tuple<Args...>;
};


} // namespace conserv
