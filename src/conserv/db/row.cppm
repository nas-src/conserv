export module conserv.db:row;

import std;
import conserv;
import :error;
import :value;
import :type_codec;


namespace conserv::db {


export
class row;


/// @brief Точка кастомизации (trait) для маппинга строки результата `db::row` в пользовательскую структуру `T`.
///
/// Специализируйте этот шаблон для своих DTO/моделей, чтобы использовать `row.as<T>()`.
///
/// @tparam T Целевой тип структуры или модели.
///
/// @code
/// struct user_dto {
///   conserv::uuid id;
///   std::string   email;
///   bool          active;
/// };
///
/// template <>
/// struct conserv::db::from_row<user_dto> {
///   static user_dto map(const conserv::db::row& r) {
///     return user_dto{
///       .id = r.get<conserv::uuid>("id"),
///       .email = r.get<std::string>("email"),
///       .active = r.get<bool>("active"),
///     };
///   }
/// };
/// @endcode
export
template <typename T>
struct from_row {
  static constexpr bool is_specialized = false;
};


export
template <typename T>
concept mappable_row = requires(const row& r) {
  { from_row<std::remove_cvref_t<T>>::map(r) } -> std::convertible_to<std::remove_cvref_t<T>>;
};


/// @brief Одна строка результата запроса к БД с типизированным доступом к колонкам по индексу или имени.
///
/// Хранит разделяемый список имён колонок и вектор сырых значений `db::value`.
/// Обеспечивает прозрачное приведение совместимых типов между разными СУБД
/// (например, `INTEGER 0/1` <-> `bool`, `BLOB(16)` или `TEXT` <-> `conserv::uuid`,
/// микросекунды Unix <-> `std::chrono::system_clock::time_point`, `std::optional<U>`),
/// а также автоматический маппинг строки в пользовательские структуры через `as<T>()`.
///
/// @code
/// struct user_dto {
///   conserv::uuid id;
///   std::string   email;
///   bool          active;
/// };
///
/// // 1. Доступ к отдельным колонкам по имени или индексу:
/// auto email = r.get<std::string>("email");
/// auto id    = r.get<conserv::uuid>(0);
///
/// // 2. Автоматический маппинг в структуру:
/// auto user  = r.as<user_dto>();
/// @endcode
export
class row {
public:
  using column_names_ptr = std::shared_ptr<
    const std::vector<std::string>
  >;

public:
  /// @brief Создаёт пустую строку результата без колонок.
  row() = default;

  /// @brief Создаёт строку результата из разделяемого списка имён колонок и вектора значений.
  /// @param column_names Указатель на вектор имён колонок (может быть `nullptr`).
  /// @param values Вектор значений ячеек в порядке следования колонок.
  row(column_names_ptr column_names, std::vector<value> values) noexcept;

  /// @brief Возвращает количество колонок в строке.
  std::size_t size() const noexcept;

  /// @brief Возвращает срез имён колонок результата (пустой, если имена не предоставлены драйвером).
  std::span<const std::string> column_names() const noexcept;

  /// @brief Проверяет, является ли значение колонки с индексом `index` равным `NULL`.
  /// @param index Нулевой индекс колонки.
  /// @return `true`, если значение колонки равно `NULL`; иначе `false`.
  /// @throws conserv::out_of_range Если `index >= size()`.
  bool is_null(std::size_t index) const;

  /// @brief Проверяет, является ли значение колонки с именем `name` равным `NULL`.
  /// @param name Имя колонки в результате запроса.
  /// @return `true`, если значение колонки равно `NULL`; иначе `false`.
  /// @throws conserv::invalid_argument Если колонка с именем `name` отсутствует.
  bool is_null(std::string_view name) const;

  /// @brief Извлекает значение колонки по индексу и преобразует его в целевой тип `T`.
  ///
  /// Поддерживает:
  /// - `db::value` (возвращает копию сырого `std::variant`);
  /// - `std::optional<U>` (возвращает `std::nullopt` при `NULL`, иначе извлекает `U`);
  /// - `bool`, любые целочисленные типы и типы с плавающей точкой (`float`, `double`);
  /// - `std::string` и `std::string_view`;
  /// - `std::vector<std::byte>`;
  /// - `conserv::uuid` (из нативного `uuid`, 16-байтного `BLOB` или 36-символьной строки);
  /// - `std::chrono::system_clock::time_point` (из `time_point` или микросекунд от эпохи Unix);
  /// - пользовательские типы со специализацией `conserv::db::type_codec<T>`.
  ///
  /// @tparam T Целевой тип значения.
  /// @param index Нулевой индекс колонки.
  /// @return Извлечённое значение типа `T`.
  /// @throws conserv::out_of_range Если `index >= size()`.
  /// @throws conserv::db::value_error Если значение в ячейке равно `NULL` (для не-`optional` типов)
  ///                                  или имеет несовместимый тип данных.
  template <typename T>
  T get(std::size_t index) const {
    const auto& raw = at_raw(index);

    if constexpr (is_specialization_v<T, std::optional>) {
      using inner_t = typename T::value_type;
      if (std::holds_alternative<std::nullptr_t>(raw)) {
        return std::nullopt;
      }
      return get<inner_t>(index);
    } else if constexpr (std::same_as<T, value>) {
      return raw;
    } else if constexpr (decodable_type<T>) {
      return type_codec<T>::decode(raw);
    } else {
      static_assert(sizeof(T) == 0, "unsupported target type in conserv::db::row::get<T>()");
    }
  }

  /// @brief Извлекает значение колонки по её имени и преобразует его в целевой тип `T`.
  /// @tparam T Целевой тип значения.
  /// @param name Имя колонки в результате запроса.
  /// @return Извлечённое значение типа `T`.
  /// @throws conserv::invalid_argument Если колонка с именем `name` отсутствует.
  /// @throws conserv::db::value_error При несовместимом типе данных или неожиданном `NULL`.
  template <typename T>
  T get(std::string_view name) const {
    return get<T>(column_index(name));
  }

  /// @brief Преобразует строку результата в пользовательскую структуру `T` через `from_row<T>::map(*this)`.
  ///
  /// Для простых агрегатных структур работает автоматически по порядку колонок;
  /// для остальных типов использует пользовательскую специализацию `conserv::db::from_row<T>`.
  ///
  /// @tparam T Целевой тип структуры или модели.
  /// @return Заполненный экземпляр типа `T`.
  template <mappable_row T>
  std::remove_cvref_t<T> as() const {
    return from_row<std::remove_cvref_t<T>>::map(*this);
  }

  /// @brief Возвращает константную ссылку на сырое значение ячейки `db::value` по индексу без копирования.
  /// @param index Нулевой индекс колонки.
  /// @throws conserv::out_of_range Если `index >= size()`.
  const value& at_raw(std::size_t index) const;

  /// @brief Возвращает константную ссылку на сырое значение ячейки `db::value` по имени колонки без копирования.
  /// @param name Имя колонки в результате запроса.
  /// @throws conserv::invalid_argument Если колонка с именем `name` отсутствует.
  const value& at_raw(std::string_view name) const;

private:
  /// @brief Ищет индекс колонки по её имени.
  std::size_t column_index(std::string_view name) const;

private:
  column_names_ptr   column_names_;
  std::vector<value> values_;
};


} // namespace conserv::db