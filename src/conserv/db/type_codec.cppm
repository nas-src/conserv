export module conserv.db:type_codec;

import std;
import conserv;
import :error;
import :value;


namespace conserv::db {


/// @brief Точка кастомизации (trait) для сериализации и десериализации встроенных,
///        пользовательских и драйвер-специфичных типов (например, JSON, ENUM, NUMERIC).
///
/// Для типов, поддерживающих только передачу в запрос (например, `std::string_view`
/// или `std::span<const std::byte>`), достаточно определить только метод `encode`.
///
/// @tparam T Пользовательский или специализированный тип данных.
///
/// @code
/// enum class user_role { user, admin };
///
/// template <>
/// struct conserv::db::type_codec<user_role> {
///   static conserv::db::value encode(user_role r) {
///     return r == user_role::admin ? "admin" : "user";
///   }
///
///   static user_role decode(const conserv::db::value& v) {
///     if (const auto* s = std::get_if<std::string>(&v)) {
///       if (*s == "admin") return user_role::admin;
///       if (*s == "user")  return user_role::user;
///     }
///     throw conserv::db::value_error("invalid user_role value in database");
///   }
/// };
/// @endcode
export
template <typename T>
struct type_codec {
  static constexpr bool is_specialized = false;
};


/// @brief Концепт типа, поддерживающего сериализацию в `db::value` через `type_codec<T>::encode`.
export
template <typename T>
concept encodable_type = requires(const T& val) {
  { type_codec<std::remove_cvref_t<T>>::encode(val) } -> std::same_as<value>;
};


/// @brief Концепт типа, поддерживающего десериализацию из `db::value` через `type_codec<T>::decode`.
export
template <typename T>
concept decodable_type = requires(const value& raw) {
  { type_codec<std::remove_cvref_t<T>>::decode(raw) } -> std::same_as<std::remove_cvref_t<T>>;
};


/// @brief Концепт типа с полной двусторонней поддержкой `type_codec<T>` (`encode` и `decode`).
export
template <typename T>
concept has_type_codec = encodable_type<T> && decodable_type<T>;


/// @brief Встроенная специализация `type_codec` для значения `NULL` (`std::nullptr_t`).
export
template <>
struct type_codec<std::nullptr_t> {
  static value encode(std::nullptr_t) noexcept {
    return nullptr;
  }

  static std::nullptr_t decode(const value& raw) {
    if (std::holds_alternative<std::nullptr_t>(raw)) {
      return nullptr;
    }
    throw value_error("column type mismatch: expected NULL");
  }
};


/// @brief Встроенная специализация `type_codec` для логического типа `bool`.
///
/// При декодировании принимает нативный `bool` (PostgreSQL), а также целое число
/// `0` / не-`0` (SQLite `INTEGER`).
export
template <>
struct type_codec<bool> {
  static value encode(bool v) noexcept {
    return v;
  }

  static bool decode(const value& raw) {
    if (const auto* b = std::get_if<bool>(&raw)) {
      return *b;
    }
    if (const auto* i = std::get_if<std::int64_t>(&raw)) {
      return *i != 0;
    }
    throw value_error("column type mismatch: expected boolean or integer");
  }
};


/// @brief Встроенная специализация `type_codec` для произвольных целочисленных типов (кроме `bool`).
export
template <std::integral T>
requires (!std::same_as<T, bool>)
struct type_codec<T> {
  static value encode(T v) noexcept {
    return static_cast<std::int64_t>(v);
  }

  static T decode(const value& raw) {
    if (const auto* i = std::get_if<std::int64_t>(&raw)) {
      return static_cast<T>(*i);
    }
    throw value_error("column type mismatch: expected integer");
  }
};


/// @brief Встроенная специализация `type_codec` для типов с плавающей точкой (`float`, `double`, `long double`).
///
/// При декодировании принимает значения с плавающей точкой, целые числа, а также
/// строковые представления чисел (например, `NUMERIC` из PostgreSQL).
export
template <std::floating_point T>
struct type_codec<T> {
  static value encode(T v) noexcept {
    return static_cast<double>(v);
  }

  static T decode(const value& raw) {
    if (const auto* d = std::get_if<double>(&raw)) {
      return static_cast<T>(*d);
    }
    if (const auto* i = std::get_if<std::int64_t>(&raw)) {
      return static_cast<T>(*i);
    }
    if (const auto* s = std::get_if<std::string>(&raw)) {
      T val{};
      const auto* end = s->data() + s->size();
      auto [ptr, ec] = std::from_chars(s->data(), end, val);
      if (ec == std::errc{} && ptr == end) {
        return val;
      }
    }
    throw value_error("column type mismatch: expected floating point or integer");
  }
};


/// @brief Встроенная специализация `type_codec` для владеющей строки `std::string`.
///
/// При декодировании принимает текстовую колонку либо форматирует `conserv::uuid` в строку.
export
template <>
struct type_codec<std::string> {
  static value encode(std::string v) noexcept {
    return std::move(v);
  }

  static std::string decode(const value& raw) {
    if (const auto* s = std::get_if<std::string>(&raw)) {
      return *s;
    }
    if (const auto* b = std::get_if<std::vector<std::byte>>(&raw)) {
      return std::string(reinterpret_cast<const char*>(b->data()), b->size());
    }
    if (const auto* u = std::get_if<uuid>(&raw)) {
      return u->to_string();
    }
    throw value_error("column type mismatch: expected text");
  }
};


/// @brief Встроенная специализация `type_codec` для невладеющего среза `std::string_view` (только кодирование).
///
/// Декодирование в `std::string_view` намеренно не предоставляется во избежание висячих ссылок
/// после разрушения объекта `db::row`.
export
template <>
struct type_codec<std::string_view> {
  static value encode(std::string_view v) {
    return std::string(v);
  }
};


/// @brief Встроенная специализация `type_codec` для владеющего бинарного буфера `std::vector<std::byte>`.
export
template <>
struct type_codec<std::vector<std::byte>> {
  static value encode(std::vector<std::byte> v) noexcept {
    return std::move(v);
  }

  static std::vector<std::byte> decode(const value& raw) {
    if (const auto* b = std::get_if<std::vector<std::byte>>(&raw)) {
      return *b;
    }
    throw value_error("column type mismatch: expected binary blob");
  }
};


/// @brief Встроенная специализация `type_codec` для невладеющего бинарного среза `std::span<Byte>` (только кодирование).
///
/// Декодирование в `std::span` намеренно не предоставляется во избежание висячих ссылок
/// после разрушения объекта `db::row`.
export
template <typename Byte>
requires (std::same_as<std::remove_const_t<Byte>, std::byte>)
struct type_codec<std::span<Byte>> {
  static value encode(std::span<Byte> v) {
    return std::vector<std::byte>(v.begin(), v.end());
  }
};


/// @brief Встроенная специализация `type_codec` для 128-битного идентификатора `conserv::uuid`.
///
/// При декодировании поддерживает нативный `conserv::uuid` (PostgreSQL `UUID`),
/// 16-байтный бинарный буфер (SQLite `BLOB`) и стандартное строковое представление (SQLite `TEXT`).
export
template <>
struct type_codec<uuid> {
  static value encode(uuid v) noexcept {
    return v;
  }

  static uuid decode(const value& raw) {
    if (const auto* u = std::get_if<uuid>(&raw)) {
      return *u;
    }
    if (const auto* b = std::get_if<std::vector<std::byte>>(&raw)) {
      if (b->size() == uuid::byte_size) {
        uuid::bytes_type arr{};
        std::memcpy(arr.data(), b->data(), uuid::byte_size);
        return uuid{arr};
      }
    }
    if (const auto* s = std::get_if<std::string>(&raw)) {
      if (auto parsed = uuid::parse(*s)) {
        return *parsed;
      }
    }
    throw value_error("column type mismatch or invalid UUID format");
  }
};


/// @brief Встроенная специализация `type_codec` для временной метки `std::chrono::system_clock::time_point`.
///
/// При декодировании принимает нативный `time_point` либо целое количество микросекунд
/// с начала эпохи Unix (1970-01-01 00:00:00 UTC).
export
template <>
struct type_codec<std::chrono::system_clock::time_point> {
  static value encode(std::chrono::system_clock::time_point v) noexcept {
    return v;
  }

  static std::chrono::system_clock::time_point decode(const value& raw) {
    using namespace std::chrono;
    if (const auto* tp = std::get_if<system_clock::time_point>(&raw)) {
      return *tp;
    }
    if (const auto* i = std::get_if<std::int64_t>(&raw)) {
      return system_clock::time_point(microseconds{*i});
    }
    throw value_error("column type mismatch: expected timestamp or integer microseconds");
  }
};


/// @brief Встроенная специализация `type_codec` для календарной даты `std::chrono::year_month_day`.
export
template <>
struct type_codec<std::chrono::year_month_day> {
  static value encode(std::chrono::year_month_day d) {
    if (!d.ok()) {
      throw value_error("invalid calendar date (year_month_day)");
    }
    return d;
  }

  static std::chrono::year_month_day decode(const value& raw) {
    using namespace std::chrono;
    if (const auto* ymd = std::get_if<year_month_day>(&raw)) {
      return *ymd;
    }
    if (const auto* tp = std::get_if<system_clock::time_point>(&raw)) {
      return year_month_day{floor<days>(*tp)};
    }
    if (const auto* i = std::get_if<std::int64_t>(&raw)) {
      return year_month_day{sys_days{days{*i}}};
    }
    if (const auto* s = std::get_if<std::string>(&raw)) {
      int yr = 0, mo = 0, dy = 0;
      auto parse_part = [](std::string_view sv, int& out) noexcept -> bool {
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
        return ec == std::errc{} && ptr == sv.data() + sv.size();
      };

      if (s->size() >= 10 && (*s)[4] == '-' && (*s)[7] == '-' &&
          parse_part(std::string_view{*s}.substr(0, 4), yr) &&
          parse_part(std::string_view{*s}.substr(5, 2), mo) &&
          parse_part(std::string_view{*s}.substr(8, 2), dy)) {

        year_month_day ymd{year{yr}, month{static_cast<unsigned>(mo)}, day{static_cast<unsigned>(dy)}};
        if (ymd.ok()) {
          return ymd;
        }
      }
    }
    throw value_error("column type mismatch or invalid DATE format");
  }
};


/// @brief Преобразует произвольный поддерживаемый C++ тип в унифицированное `db::value`.
///
/// Поддерживает прямую передачу `value`, `std::optional<U>` (пустое значение превращается
/// в `nullptr`), строковые литералы и любые типы, удовлетворяющие концепту `encodable_type<T>`.
///
/// @tparam T Тип кодируемого аргумента.
/// @param v Значение для преобразования.
/// @return Экземпляр `db::value`.
export
template <typename T>
value to_value(T&& v) {
  using clean_t = std::remove_cvref_t<T>;
  if constexpr (std::same_as<clean_t, value>) {
    return std::forward<T>(v);
  } else if constexpr (std::same_as<clean_t, std::nullopt_t>) {
    return nullptr;
  } else if constexpr (is_specialization_v<clean_t, std::optional>) {
    if (!v.has_value()) {
      return nullptr;
    }
    return to_value(*std::forward<T>(v));
  } else if constexpr (std::convertible_to<clean_t, std::string_view> && !std::same_as<clean_t, std::string>) {
    // Для строковых литералов const char[N] и const char*
    return std::string(std::string_view(v));
  } else if constexpr (encodable_type<clean_t>) {
    return type_codec<clean_t>::encode(std::forward<T>(v));
  } else {
    static_assert(sizeof(clean_t) == 0, "unsupported parameter type for conserv::db::to_value");
  }
}


/// @brief Упаковывает произвольный набор аргументов в вектор std::vector<db::value>
///        для передачи в параметризованные SQL-запросы драйверов БД.
///
/// @tparam Args Типы параметров запроса.
/// @param args Значения параметров запроса.
/// @return Вектор std::vector<db::value> в порядке передачи аргументов.
export
template <typename... Args>
std::vector<value> pack_values(Args&&... args) {
  std::vector<value> values;
  values.reserve(sizeof...(Args));
  (values.push_back(to_value(std::forward<Args>(args))), ...);
  return values;
}


} // namespace conserv::db