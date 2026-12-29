export module conserv.db.pg:range;

import std;
import conserv;
import conserv.db;
import :wire;


namespace conserv::db::pg {


/// @brief Тип границы диапазона PostgreSQL: включённая (`[` / `]`) или исключённая (`(` / `)`).
export
enum class bound_type : std::uint8_t {
  inclusive, ///< Граница включена в диапазон (`[` или `]`).
  exclusive, ///< Граница исключена из диапазона (`(` или `)`).
};


/// @brief Конечная граница диапазона со значением типа `T` и признаком включения.
export
template <typename T>
struct range_bound {
  T          value{};
  bound_type type = bound_type::inclusive;

  friend bool operator==(const range_bound&, const range_bound&) = default;
};


/// @brief Универсальное представление диапазонного типа PostgreSQL
/// (`int4range`, `int8range`, `tstzrange`, `daterange`, `numrange` и др.).
export
template <typename T>
class range {
public:
  static constexpr range empty() noexcept {
    range r;
    r.empty_ = true;
    return r;
  }

  static constexpr range closed_open(T lower, T upper) {
    return range(
      range_bound<T>{std::move(lower), bound_type::inclusive},
      range_bound<T>{std::move(upper), bound_type::exclusive}
    );
  }

  static constexpr range closed(T lower, T upper) {
    return range(
      range_bound<T>{std::move(lower), bound_type::inclusive},
      range_bound<T>{std::move(upper), bound_type::inclusive}
    );
  }

  static constexpr range open(T lower, T upper) {
    return range(
      range_bound<T>{std::move(lower), bound_type::exclusive},
      range_bound<T>{std::move(upper), bound_type::exclusive}
    );
  }

  constexpr range() noexcept = default;

  constexpr range(
    std::optional<range_bound<T>> lower,
    std::optional<range_bound<T>> upper
  ) noexcept
    : empty_(false)
    , lower_(std::move(lower))
    , upper_(std::move(upper)) {
  }

  constexpr bool is_empty() const noexcept {
    return empty_;
  }

  constexpr const std::optional<range_bound<T>>& lower() const noexcept {
    return lower_;
  }

  constexpr const std::optional<range_bound<T>>& upper() const noexcept {
    return upper_;
  }

  friend bool operator==(const range&, const range&) = default;

private:
  bool                          empty_ = false;
  std::optional<range_bound<T>> lower_{};
  std::optional<range_bound<T>> upper_{};
};


/// @brief Диапазон 32-битных целых чисел (`int4range` в PostgreSQL).
export
using int4_range = range<std::int32_t>;

/// @brief Диапазон 64-битных целых чисел (`int8range` в PostgreSQL).
export
using int8_range = range<std::int64_t>;

/// @brief Диапазон чисел с плавающей точкой (`numrange` / `float8range`).
export
using float8_range = range<double>;

/// @brief Диапазон меток времени с часовым поясом (`tstzrange` / `tsrange` в PostgreSQL).
export
using tstz_range = range<std::chrono::system_clock::time_point>;

/// @brief Диапазон календарных дат (`daterange` в PostgreSQL).
export
using date_range = range<std::chrono::year_month_day>;


} // namespace conserv::db::pg


/// @brief Специализация `conserv::db::type_codec` для диапазонов PostgreSQL `conserv::db::pg::range<T>`.
export
template <typename T>
requires conserv::db::encodable_type<T>
struct conserv::db::type_codec<conserv::db::pg::range<T>> {
  static conserv::db::value encode(const conserv::db::pg::range<T>& r) {
    if (r.is_empty()) {
      return std::string("empty");
    }

    std::string out;
    if (const auto& lb = r.lower()) {
      out.push_back(lb->type == conserv::db::pg::bound_type::inclusive ? '[' : '(');
      out.append(conserv::db::pg::detail::format_literal_element(conserv::db::to_value(lb->value)));
    } else {
      out.push_back('(');
    }

    out.push_back(',');

    if (const auto& ub = r.upper()) {
      out.append(conserv::db::pg::detail::format_literal_element(conserv::db::to_value(ub->value)));
      out.push_back(ub->type == conserv::db::pg::bound_type::inclusive ? ']' : ')');
    } else {
      out.push_back(')');
    }

    return out;
  }

  static conserv::db::pg::range<T> decode(const conserv::db::value& raw) requires conserv::db::decodable_type<T> {
    const auto* a = std::get_if<std::any>(&raw);
    if (!a) {
      throw conserv::db::value_error("column type mismatch: expected binary PostgreSQL range");
    }

    if (const auto* direct = std::any_cast<conserv::db::pg::range<T>>(a)) {
      return *direct;
    }

    // Поддержка чтения int4range (range<int64_t> в wire.cpp) как range<int32_t> и др.
    if constexpr (std::integral<T> && !std::same_as<T, bool>) {
      if (const auto* r64 = std::any_cast<conserv::db::pg::range<std::int64_t>>(a)) {
        if (r64->is_empty()) {
          return conserv::db::pg::range<T>::empty();
        }
        std::optional<conserv::db::pg::range_bound<T>> lb;
        std::optional<conserv::db::pg::range_bound<T>> ub;
        if (const auto& l = r64->lower()) {
          lb = conserv::db::pg::range_bound<T>{static_cast<T>(l->value), l->type};
        }
        if (const auto& u = r64->upper()) {
          ub = conserv::db::pg::range_bound<T>{static_cast<T>(u->value), u->type};
        }
        return conserv::db::pg::range<T>(std::move(lb), std::move(ub));
      }
    }

    throw conserv::db::value_error("std::any inside value holds incompatible range type");
  }
};
