export module conserv.db:value;

import std;
import conserv;


namespace conserv::db {


/// @brief Универсальное типизированное значение параметра или ячейки результата SQL-запроса.
///
/// Является промежуточным представлением данных между C++ типами и драйверами
/// конкретных СУБД (SQLite, PostgreSQL). Поддерживает:
/// - `std::nullptr_t` (`NULL`)
/// - `bool` (`BOOLEAN`)
/// - `std::int64_t` (`INTEGER` / `BIGINT`)
/// - `double` (`REAL` / `DOUBLE PRECISION`)
/// - `std::string` (`TEXT` / `VARCHAR`)
/// - `std::vector<std::byte>` (`BLOB` / `BYTEA`)
/// - `uuid` (`UUID` / 16-байтный `BLOB`)
/// - `std::chrono::system_clock::time_point` (`TIMESTAMP` / `TIMESTAMPTZ`)
/// - `std::chrono::year_month_day` (`DATE`)
/// - `std::any` (драйвер-специфичные составные типы, например диапазоны и массивы PostgreSQL)
export
using value = std::variant<
  std::nullptr_t,
  bool,
  std::int64_t,
  double,
  std::string,
  std::vector<std::byte>,
  uuid,
  std::chrono::system_clock::time_point,
  std::chrono::year_month_day,
  std::any
>;


} // namespace conserv::db