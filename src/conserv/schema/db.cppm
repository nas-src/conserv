export module conserv.schema:db;

import std;
import conserv;
import conserv.db;
import :error;
import :mapping;
import :json;


namespace conserv::schema::db {


/// @brief Обёртка для прозрачной передачи и чтения вложенных DTO / коллекций в SQL-колонках типа `JSON` / `JSONB`.
///
/// При передаче в параметризованный SQL-запрос (`execute`, `query`) автоматически
/// сериализует значение `value` в строку JSON без промежуточного DOM.
///
/// @tparam T Сериализуемый тип (например, структура с `schema::descriptor<T>`, `std::vector` или `std::map`).
///
/// @code
/// co_await conn.execute(
///   "INSERT INTO users (id, profile) VALUES ($1, $2)",
///   user.id,
///   conserv::schema::db::json_column{user.profile}
/// );
/// @endcode
export
template <typename T>
struct json_column {
  /// @brief Хранимое значение C++, сериализуемое в JSON.
  T value{};

  /// @brief Создаёт обёртку со значением по умолчанию.
  json_column() = default;

  /// @brief Создаёт обёртку из значения `v`.
  explicit json_column(T v) noexcept(std::is_nothrow_move_constructible_v<T>)
    : value(std::move(v)) {
  }

  /// @brief Неявное преобразование к изменяемой ссылке на внутреннее значение `T`.
  operator T&() noexcept {
    return value;
  }

  /// @brief Неявное преобразование к константной ссылке на внутреннее значение `T`.
  operator const T&() const noexcept {
    return value;
  }
};

template <typename T>
json_column(T) -> json_column<T>;


/// @brief Адаптер одной строки результата `conserv::db::row` к концепту `schema::pull_reader`.
///
/// Позволяет напрямую десериализовать строку БД в любой DTO со специализацией `schema::descriptor<T>`
/// без промежуточного DOM и без копирования ячеек. При встрече вложенного объекта или массива
/// (например, строковой колонки `JSON` / `JSONB`) автоматически переключается на `json::reader`.
export
class row_reader {
public:
  /// @brief Создаёт потоковый ридер токенов поверх строки результата `r`.
  explicit row_reader(const conserv::db::row& r) noexcept;

  /// @brief Всегда возвращает `false`, так как строка `db::row` уже находится в памяти.
  bool needs_refill() const noexcept;

  /// @brief Пустая операция для совместимости с концептом `schema::pull_reader`.
  awaitable<void> refill();

  /// @brief Возвращает тип следующего токена (имя колонки, значение ячейки или конец строки).
  token_kind peek();

  /// @brief Потребляет значение `NULL` в текущей ячейке БД.
  void consume_null();

  /// @brief Считывает логическое значение (`bool` или `INTEGER 0/1` из SQLite) из текущей ячейки.
  bool read_bool();

  /// @brief Считывает 64-битное целое число из текущей ячейки.
  std::int64_t read_int();

  /// @brief Считывает число с плавающей точкой (`double`, `int64_t` или строковый `NUMERIC`) из текущей ячейки.
  double read_double();

  /// @brief Считывает строковое представление текущей ячейки (`TEXT`, `UUID`, `DATE`, `TIMESTAMP` или `BLOB`).
  std::string read_string();

  /// @brief Начинает чтение JSON-массива, хранящегося в текущей текстовой ячейке БД.
  void begin_array();

  /// @brief Завершает чтение JSON-массива из текущей ячейки и переходит к следующей колонке.
  void end_array();

  /// @brief Начинает чтение строки БД как объекта колонок или вложенного JSON-объекта в ячейке.
  void begin_object();

  /// @brief Считывает имя текущей колонки БД (или ключ вложенного JSON-объекта).
  std::string read_key();

  /// @brief Завершает чтение строки БД (или вложенного JSON-объекта в ячейке).
  void end_object();

  /// @brief Пропускает неиспользуемую колонку в выборке `SELECT` за O(1) без копирования данных.
  void skip_value();

private:
  const conserv::db::value& current_cell() const;
  void advance_column() noexcept;

private:
  const conserv::db::row&           row_;
  std::size_t                       col_idx_ = 0;
  bool                              in_row_object_ = false;
  bool                              expect_key_ = false;
  std::optional<conserv::db::value> nested_cell_{};
  std::optional<json::reader>       nested_json_{};
  std::size_t                       nested_depth_ = 0;
};


/// @brief Десериализует строку результата БД `conserv::db::row` в структуру `T` по её `schema::descriptor<T>`.
/// @tparam T Целевой тип DTO со специализацией `conserv::schema::descriptor<T>`.
/// @param r Строка результата SQL-запроса.
/// @return Заполненный экземпляр `T`.
/// @throws conserv::schema::type_mismatch_error При несовместимом типе колонки.
/// @throws conserv::schema::missing_field_error При отсутствии обязательного поля в выборке `SELECT`.
export
template <has_descriptor T>
T decode_row(const conserv::db::row& r) {
  row_reader reader(r);
  return deserialize_sync<T>(reader);
}


} // namespace conserv::schema::db


/// @brief Автоматическая специализация `conserv::db::from_row<T>` для всех структур
///        со специализацией `conserv::schema::descriptor<T>`.
///
/// Обеспечивает прозрачную работу `conn.query_as<T>()`, `conn.query_one_as<T>()`,
/// `conn.stream_as<T>()` и `row.as<T>()` без ручного написания мапперов.
export
template <conserv::schema::has_descriptor T>
requires std::default_initializable<T>
struct conserv::db::from_row<T> {
  /// @brief Преобразует строку результата `r` в экземпляр `T`.
  static T map(const conserv::db::row& r) {
    return conserv::schema::db::decode_row<T>(r);
  }
};


/// @brief Автоматическая специализация `conserv::db::type_codec<E>` для всех перечислений
///        со специализацией `conserv::schema::enum_mapping<E>`.
///
/// Кодирует значения перечисления в строковые литералы для SQL-параметров
/// и декодирует текстовые колонки обратно в значения `E`.
export
template <conserv::schema::has_enum_mapping E>
struct conserv::db::type_codec<E> {
  /// @brief Преобразует значение перечисления `e` в строковое `db::value`.
  static conserv::db::value encode(E e) {
    for (const auto& [enum_val, name] : conserv::schema::enum_mapping<E>::entries) {
      if (enum_val == e) {
        return std::string(name);
      }
    }
    throw conserv::db::value_error("unmapped enum value in conserv::db::type_codec");
  }

  /// @brief Восстанавливает значение перечисления `E` из текстового `db::value`.
  static E decode(const conserv::db::value& raw) {
    if (const auto* s = std::get_if<std::string>(&raw)) {
      for (const auto& [enum_val, name] : conserv::schema::enum_mapping<E>::entries) {
        if (name == *s) {
          return enum_val;
        }
      }
      throw conserv::db::value_error(std::format("unknown enum value '{}' in database column", *s));
    }
    throw conserv::db::value_error("column type mismatch: expected text for enum mapping");
  }
};


/// @brief Специализация `conserv::db::type_codec` для обёртки `conserv::schema::db::json_column<T>`.
///
/// Сериализует `T` в JSON-строку для записи в колонки `JSON` / `JSONB` и десериализует
/// текстовые или бинарные JSON-ячейки обратно в `T`.
export
template <typename T>
struct conserv::db::type_codec<conserv::schema::db::json_column<T>> {
  /// @brief Сериализует обёрнутое значение `col.value` в строку JSON.
  static conserv::db::value encode(const conserv::schema::db::json_column<T>& col) {
    return conserv::schema::json::encode(col.value);
  }

  /// @brief Десериализует строку или `BLOB` с JSON из ячейки БД обратно в `json_column<T>`.
  static conserv::schema::db::json_column<T> decode(const conserv::db::value& raw) {
    if (const auto* s = std::get_if<std::string>(&raw)) {
      return conserv::schema::db::json_column<T>{conserv::schema::json::decode<T>(*s)};
    }
    if (const auto* b = std::get_if<std::vector<std::byte>>(&raw)) {
      const std::string_view sv(reinterpret_cast<const char*>(b->data()), b->size());
      return conserv::schema::db::json_column<T>{conserv::schema::json::decode<T>(sv)};
    }
    throw conserv::db::value_error("column type mismatch: expected JSON text or blob for json_column<T>");
  }
};
