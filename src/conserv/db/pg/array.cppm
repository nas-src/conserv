export module conserv.db.pg:array;

import std;
import conserv;
import conserv.db;
import :wire;


namespace conserv::db::pg {


/// @brief Массив логических значений (`boolean[]` в PostgreSQL).
export
using bool_array = std::vector<bool>;

/// @brief Массив 32-битных целых чисел (`integer[]` / `int4[]` в PostgreSQL).
export
using int4_array = std::vector<std::int32_t>;

/// @brief Массив 64-битных целых чисел (`bigint[]` / `int8[]` в PostgreSQL).
export
using int8_array = std::vector<std::int64_t>;

/// @brief Массив чисел с плавающей точкой (`double precision[]` / `float8[]` в PostgreSQL).
export
using float8_array = std::vector<double>;

/// @brief Массив строк UTF-8 (`text[]` / `varchar[]` в PostgreSQL).
export
using text_array = std::vector<std::string>;

/// @brief Массив 128-битных идентификаторов (`uuid[]` в PostgreSQL).
export
using uuid_array = std::vector<conserv::uuid>;

/// @brief Массив календарных дат (`date[]` в PostgreSQL).
export
using date_array = std::vector<std::chrono::year_month_day>;

/// @brief Массив меток времени (`timestamptz[]` / `timestamp[]` в PostgreSQL).
export
using tstz_array = std::vector<std::chrono::system_clock::time_point>;


} // namespace conserv::db::pg


/// @brief Специализация `conserv::db::type_codec` для одномерных массивов PostgreSQL `std::vector<T>`.
export
template <typename T>
requires (!std::same_as<T, std::byte> && conserv::db::encodable_type<T>)
struct conserv::db::type_codec<std::vector<T>> {
  static conserv::db::value encode(const std::vector<T>& vec) {
    std::string out = "{";
    for (std::size_t i = 0; i < vec.size(); ++i) {
      if (i > 0) {
        out.push_back(',');
      }
      out.append(conserv::db::pg::detail::format_literal_element(conserv::db::to_value(vec[i])));
    }
    out.push_back('}');
    return out;
  }

  static std::vector<T> decode(const conserv::db::value& raw) requires conserv::db::decodable_type<T> {
    const auto* a = std::get_if<std::any>(&raw);
    if (!a) {
      throw conserv::db::value_error("column type mismatch: expected binary PostgreSQL array");
    }

    const auto* items = std::any_cast<std::vector<conserv::db::value>>(a);
    if (!items) {
      throw conserv::db::value_error("std::any inside value does not hold a PostgreSQL array");
    }

    std::vector<T> out;
    out.reserve(items->size());
    for (const auto& elem : *items) {
      out.push_back(conserv::db::type_codec<T>::decode(elem));
    }
    return out;
  }
};
