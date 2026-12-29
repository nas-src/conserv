/// @file value.cppm
/// @brief Динамическое DOM-значение `conserv::schema::value` для работы с заранее неизвестными структурами данных.
export module conserv.schema:value;

import std;
import conserv;
import :error;
import :mapping;


namespace conserv::schema {


export class value;

/// @brief Динамический массив элементов `value`.
export
using array = std::vector<value>;

/// @brief Динамический ассоциативный словарь (`key -> value`) с поддержкой гетерогенного поиска (`std::string_view`).
export
using object = std::map<std::string, value, std::less<>>;


/// @brief Динамическое типизированное значение для произвольных JSON/YAML-документов и вложенных структур.
///
/// Используется как обычное поле внутри DTO с `descriptor<T>`, в коллекциях (`std::vector<value>`),
/// или напрямую с `schema::json::decode<schema::value>(...)` / `schema::yaml::decode<schema::value>(...)`.
///
/// @code
/// conserv::schema::value doc = conserv::schema::json::decode<conserv::schema::value>(raw_json);
/// if (doc.is_object()) {
///   std::string_view name = doc["user"]["name"].as<std::string_view>();
/// }
/// @endcode
export
class value {
public:
  using storage_type = std::variant<
    std::nullptr_t,
    bool,
    std::int64_t,
    std::uint64_t,
    double,
    std::string,
    array,
    object
  >;

  /// @brief Создаёт значение `null`.
  value() noexcept = default;

  /// @brief Создаёт значение `null` из `std::nullptr_t`.
  value(std::nullptr_t) noexcept;

  /// @brief Создаёт булево значение.
  value(bool v) noexcept;

  /// @brief Создаёт знаковое целочисленное значение (расширяется до `std::int64_t`).
  template <std::signed_integral T>
  requires (!std::same_as<std::remove_cvref_t<T>, bool>)
  value(T v) noexcept
    : data_(static_cast<std::int64_t>(v)) {
  }

  /// @brief Создаёт беззнаковое целочисленное значение (расширяется до `std::uint64_t`).
  template <std::unsigned_integral T>
  requires (!std::same_as<std::remove_cvref_t<T>, bool>)
  value(T v) noexcept
    : data_(static_cast<std::uint64_t>(v)) {
  }

  /// @brief Создаёт числовое значение с плавающей точкой (преобразуется в `double`).
  template <std::floating_point T>
  value(T v) noexcept
    : data_(static_cast<double>(v)) {
  }

  /// @brief Создаёт строковое значение из `std::string`.
  value(std::string v) noexcept;

  /// @brief Создаёт строковое значение из `std::string_view`.
  value(std::string_view v);

  /// @brief Создаёт строковое значение из C-строки (при `nullptr` бросает `invalid_argument` или создаёт пустую строку).
  value(const char* v);

  /// @brief Создаёт значение-массив.
  value(array v) noexcept;

  /// @brief Создаёт значение-объект (ассоциативный словарь).
  value(object v) noexcept;

  /// @brief Возвращает константную ссылку на внутренний `std::variant` для работы через `std::visit`.
  const storage_type& data() const noexcept;

  /// @brief Возвращает изменяемую ссылку на внутренний `std::variant`.
  storage_type& data() noexcept;

  /// @brief Проверяет, хранит ли экземпляр значение `null`.
  bool is_null() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр булево значение `bool`.
  bool is_bool() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр знаковое целое `std::int64_t`.
  bool is_int() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр беззнаковое целое `std::uint64_t`.
  bool is_uint() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр число с плавающей точкой `double`.
  bool is_float() const noexcept;

  /// @brief Проверяет, является ли значение любым числовым типом (`int64_t`, `uint64_t` или `double`).
  bool is_number() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр строку `std::string`.
  bool is_string() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр массив `schema::array`.
  bool is_array() const noexcept;

  /// @brief Проверяет, хранит ли экземпляр объект `schema::object`.
  bool is_object() const noexcept;

  /// @brief Возвращает указатель на значение типа `T` или `nullptr`, если активен другой тип.
  template <typename T>
  const T* get_if() const noexcept {
    return std::get_if<T>(&data_);
  }

  /// @brief Возвращает изменяемый указатель на значение типа `T` или `nullptr`.
  template <typename T>
  T* get_if() noexcept {
    return std::get_if<T>(&data_);
  }

  /// @brief Извлекает значение типа `T` (поддерживает числовые приведения и `std::string_view`).
  /// @throws conserv::schema::type_mismatch_error Если хранимый тип несовместим с `T`.
  template <typename T>
  decltype(auto) as() const {
    if constexpr (std::same_as<T, bool>) {
      if (const auto* p = std::get_if<bool>(&data_)) return *p;
      throw type_mismatch_error("expected bool in schema::value");
    } else if constexpr (std::signed_integral<T>) {
      if (const auto* p = std::get_if<std::int64_t>(&data_)) {
        if (std::in_range<T>(*p)) {
          return static_cast<T>(*p);
        }
        throw type_mismatch_error("signed integer out of range in schema::value");
      }
      if (const auto* p = std::get_if<std::uint64_t>(&data_)) {
        if (std::in_range<T>(*p)) {
          return static_cast<T>(*p);
        }
        throw type_mismatch_error("unsigned integer out of signed range in schema::value");
      }
      throw type_mismatch_error("expected signed integer in schema::value");
    } else if constexpr (std::unsigned_integral<T>) {
      if (const auto* p = std::get_if<std::uint64_t>(&data_)) {
        if (std::in_range<T>(*p)) {
          return static_cast<T>(*p);
        }
        throw type_mismatch_error("unsigned integer out of range in schema::value");
      }
      if (const auto* p = std::get_if<std::int64_t>(&data_)) {
        if (std::in_range<T>(*p)) {
          return static_cast<T>(*p);
        }
        throw type_mismatch_error("signed integer out of unsigned range in schema::value");
      }
      throw type_mismatch_error("expected unsigned integer in schema::value");
    } else if constexpr (std::floating_point<T>) {
      if (const auto* p = std::get_if<double>(&data_)) return static_cast<T>(*p);
      if (const auto* p = std::get_if<std::int64_t>(&data_)) return static_cast<T>(*p);
      if (const auto* p = std::get_if<std::uint64_t>(&data_)) return static_cast<T>(*p);
      throw type_mismatch_error("expected number in schema::value");
    } else if constexpr (std::same_as<T, std::string_view>) {
      if (const auto* p = std::get_if<std::string>(&data_)) return std::string_view{*p};
      throw type_mismatch_error("expected string in schema::value");
    } else {
      if (const auto* p = std::get_if<T>(&data_)) return (*p);
      throw type_mismatch_error("unexpected type requested from schema::value");
    }
  }

  /// @brief Возвращает ссылку на элемент объекта по ключу `key`
  ///        (автоматически превращает `null` в пустой `object` и создаёт `null`-запись при отсутствии ключа).
  /// @param key Ключ поля объекта.
  /// @return Изменяемая ссылка на значение поля.
  /// @throws conserv::schema::type_mismatch_error Если текущее значение не является ни `object`, ни `null`.
  value& operator[](std::string_view key);

  /// @brief Возвращает константную ссылку на элемент объекта по ключу `key`
  ///        или ссылку на статический `null`, если значение не является объектом или ключ отсутствует.
  /// @param key Ключ поля объекта.
  /// @return Константная ссылка на значение поля либо на `null`.
  const value& operator[](std::string_view key) const noexcept;

  /// @brief Возвращает изменяемую ссылку на элемент массива по индексу `index`.
  /// @param index Индекс элемента в массиве (`0..size()-1`).
  /// @throws conserv::schema::type_mismatch_error Если текущее значение не является массивом `schema::array`.
  /// @throws conserv::out_of_range Если `index >= size()`.
  value& operator[](std::size_t index);

  /// @brief Возвращает константную ссылку на элемент массива по индексу `index`.
  /// @param index Индекс элемента в массиве (`0..size()-1`).
  /// @throws conserv::schema::type_mismatch_error Если текущее значение не является массивом `schema::array`.
  /// @throws conserv::out_of_range Если `index >= size()`.
  const value& operator[](std::size_t index) const;

  /// @brief Проверяет наличие ключа `key` в объекте (`false`, если значение не является `schema::object`).
  /// @param key Искомый ключ.
  bool contains(std::string_view key) const noexcept;

  /// @brief Возвращает количество элементов для `object`, `array` или длину строки для `string` (`0` для остальных типов).
  std::size_t size() const noexcept;

  /// @brief Рекурсивное сравнение двух динамических значений `value` на равенство.
  friend bool operator==(const value&, const value&) = default;

private:
  storage_type data_{nullptr};
};


/// @brief Специализация `conserv::schema::codec` для динамического DOM-типа `conserv::schema::value`.
///
/// Обеспечивает как синхронную (`serialize` / `deserialize`), так и потоковую асинхронную
/// (`serialize_to` / `deserialize_from`) сериализацию и десериализацию произвольных
/// деревьев данных в JSON, YAML и других форматах, поддерживающих `push_writer` и `pull_reader`.
export
template <>
struct codec<value> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const value& v, std::size_t depth = 0) {
    if (depth > max_recursion_depth) {
      throw schema_error("maximum nesting depth exceeded while serializing schema::value");
    }

    std::visit([&](const auto& item) {
      using T = std::decay_t<decltype(item)>;
      if constexpr (std::same_as<T, std::nullptr_t>) {
        writer.write_null();
      } else if constexpr (std::same_as<T, bool>) {
        writer.write_bool(item);
      } else if constexpr (std::same_as<T, std::int64_t>) {
        writer.write_int(item);
      } else if constexpr (std::same_as<T, std::uint64_t>) {
        if (item > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
          throw type_mismatch_error("uint64 value in schema::value exceeds int64_t max");
        }
        writer.write_int(static_cast<std::int64_t>(item));
      } else if constexpr (std::same_as<T, double>) {
        writer.write_double(item);
      } else if constexpr (std::same_as<T, std::string>) {
        writer.write_string(item);
      } else if constexpr (std::same_as<T, array>) {
        writer.begin_array();
        for (const auto& elem : item) {
          serialize(writer, elem, depth + 1);
        }
        writer.end_array();
      } else if constexpr (std::same_as<T, object>) {
        writer.begin_object();
        for (const auto& [k, val] : item) {
          writer.write_key(k);
          serialize(writer, val, depth + 1);
        }
        writer.end_object();
      }
    }, v.data());
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const value& v, std::size_t depth = 0) {
    if (depth > max_recursion_depth) {
      throw schema_error("maximum nesting depth exceeded while serializing schema::value");
    }

    if (const auto* arr = v.get_if<array>()) {
      writer.begin_array();
      for (const auto& elem : *arr) {
        co_await serialize_to(writer, elem, depth + 1);
        if (writer.needs_flush()) {
          co_await writer.flush();
        }
      }
      writer.end_array();
    } else if (const auto* obj = v.get_if<object>()) {
      writer.begin_object();
      for (const auto& [k, val] : *obj) {
        writer.write_key(k);
        co_await serialize_to(writer, val, depth + 1);
        if (writer.needs_flush()) {
          co_await writer.flush();
        }
      }
      writer.end_object();
    } else {
      serialize(writer, v, depth);
      if (writer.needs_flush()) {
        co_await writer.flush();
      }
    }
  }

  template <pull_reader Reader>
  static value deserialize(Reader& reader, std::size_t depth = 0) {
    if (depth > max_recursion_depth) {
      throw schema_error("maximum nesting depth exceeded while deserializing schema::value");
    }

    switch (reader.peek()) {
      case token_kind::null_val:
        reader.consume_null();
        return value{nullptr};

      case token_kind::bool_val:
        return value{reader.read_bool()};

      case token_kind::int_val:
        return value{reader.read_int()};

      case token_kind::double_val:
        return value{reader.read_double()};

      case token_kind::string_val:
        return value{reader.read_string()};

      case token_kind::array_start: {
        reader.begin_array();
        array arr;
        while (reader.peek() != token_kind::array_end) {
          arr.push_back(deserialize(reader, depth + 1));
        }
        reader.end_array();
        return value{std::move(arr)};
      }

      case token_kind::object_start: {
        reader.begin_object();
        object obj;
        while (reader.peek() != token_kind::object_end) {
          std::string key = reader.read_key();
          value val = deserialize(reader, depth + 1);
          obj.insert_or_assign(std::move(key), std::move(val));
        }
        reader.end_object();
        return value{std::move(obj)};
      }

      default:
        throw type_mismatch_error("unexpected token while deserializing schema::value");
    }
  }

  template <pull_reader Reader>
  static awaitable<value> deserialize_from(Reader& reader, std::size_t depth = 0) {
    if (depth > max_recursion_depth) {
      throw schema_error("maximum nesting depth exceeded while deserializing schema::value");
    }

    if (reader.needs_refill()) {
      co_await reader.refill();
    }

    switch (reader.peek()) {
      case token_kind::array_start: {
        reader.begin_array();
        array arr;
        while (true) {
          if (reader.needs_refill()) {
            co_await reader.refill();
          }
          if (reader.peek() == token_kind::array_end) {
            break;
          }
          arr.push_back(co_await deserialize_from(reader, depth + 1));
        }
        reader.end_array();
        co_return value{std::move(arr)};
      }

      case token_kind::object_start: {
        reader.begin_object();
        object obj;
        while (true) {
          if (reader.needs_refill()) {
            co_await reader.refill();
          }
          if (reader.peek() == token_kind::object_end) {
            break;
          }
          std::string key = reader.read_key();
          if (reader.needs_refill()) {
            co_await reader.refill();
          }
          value val = co_await deserialize_from(reader, depth + 1);
          obj.insert_or_assign(std::move(key), std::move(val));
        }
        reader.end_object();
        co_return value{std::move(obj)};
      }

      default:
        co_return deserialize(reader, depth);
    }
  }
};


} // namespace conserv::schema

