/// @file mapping.cppm
/// @brief Декларативный Zero-DOM маппинг C++ структур (DTO), перечислений и контейнеров
///        поверх потоковых интерфейсов `push_writer` и `pull_reader`.
///
/// Раздел определяет:
/// - Точки кастомизации:
///   - `conserv::schema::descriptor<T>` — декларативное описание полей структуры через `field(...)`
///     с поддержкой флагов (`default_value`, `skip_if_null`, `read_only`, `write_only`),
///     валидаторов полей (`range`, `min_len`, `max_len`, `non_empty`, `regex`, `validate`)
///     и кросс-полевой валидации объекта (`descriptor<T>::validate`);
///   - `conserv::schema::enum_mapping<E>` — строковое отображение перечислений `enum class`;
///   - `conserv::schema::codec<T>` — единый контракт сериализации/десериализации для встроенных
///     и пользовательских типов (включая рекурсивные структуры через `std::unique_ptr`/`std::shared_ptr`).
/// - Главные диспетчеры:
///   - Синхронные: `serialize_sync`, `deserialize_sync` (0 корутин, 0 промежуточного DOM);
///   - Потоковые (асинхронные): `serialize_to`, `deserialize_from` (сброс и подгрузка чанками по 8 КБ).
///
/// @example
/// @code
/// import conserv;
/// import conserv.schema;
///
/// enum class user_role { guest, member, admin };
///
/// struct user_dto {
///   conserv::uuid               id{};
///   std::string                 email;
///   user_role                   role = user_role::member;
///   std::optional<std::string>  bio{};
///   std::unique_ptr<user_dto>   manager{};
/// };
///
/// template <>
/// struct conserv::schema::enum_mapping<user_role> {
///   static constexpr std::array entries = {
///     std::pair{user_role::guest,  "guest"},
///     std::pair{user_role::member, "member"},
///     std::pair{user_role::admin,  "admin"},
///   };
/// };
///
/// template <>
/// struct conserv::schema::descriptor<user_dto> {
///   static constexpr auto fields = std::make_tuple(
///     field("id",      &user_dto::id),
///     field("email",   &user_dto::email, non_empty(), regex(R"(.+@.+\..+)")),
///     field("role",    &user_dto::role,  default_value),
///     field("bio",     &user_dto::bio,   skip_if_null),
///     field("manager", &user_dto::manager, skip_if_null)
///   );
/// };
///
/// // Один и тот же DTO работает с JSON и YAML без промежуточного DOM:
/// auto json_str = conserv::schema::json::encode(user);
/// auto dto      = conserv::schema::json::decode<user_dto>(json_str);
/// auto yaml_str = conserv::schema::yaml::encode(dto);
/// @endcode
export module conserv.schema:mapping;

import std;
import conserv;
import :error;
import :validation;


namespace conserv::schema {


/// @brief Тип очередного токена в потоковом Pull-ридере (`json::reader` / `yaml::reader`).
export
enum class token_kind : std::uint8_t {
  end_of_input,
  null_val,
  bool_val,
  int_val,
  double_val,
  string_val,
  array_start,
  array_end,
  object_start,
  object_end,
};


/// @brief Флаги поведения поля при сериализации и десериализации DTO.
///
/// Флаги комбинируются побитовым `|` (например, `skip_if_null | default_value`).
export
enum class field_flags : std::uint8_t {
  none          = 0,      ///< Обязательное поле без дополнительных модификаторов.
  default_value = 1 << 0, ///< Не выбрасывать `missing_field_error` при отсутствии ключа (оставить значение из конструктора).
  skip_if_null  = 1 << 1, ///< Пропускать поле при сериализации, если оно равно `nullptr` или `std::nullopt`.
  read_only     = 1 << 2, ///< Только читать при десериализации; пропускать при сериализации (подразумевает `default_value` при отсутствии ключа).
  write_only    = 1 << 3, ///< Только записывать при сериализации; игнорировать (пропускать через `skip_value()`) при десериализации.
};


/// @brief Объединяет два набора флагов `field_flags`.
export
constexpr field_flags operator|(field_flags a, field_flags b) noexcept {
  return static_cast<field_flags>(static_cast<std::uint8_t>(a) | static_cast<std::uint8_t>(b));
}


/// @brief Проверяет, установлен ли указанный флаг `flag` в наборе `set`.
export
constexpr bool has_flag(field_flags set, field_flags flag) noexcept {
  return (static_cast<std::uint8_t>(set) & static_cast<std::uint8_t>(flag)) != 0;
}


/// @brief Удобные константы флагов для декларативного описания полей в `conserv::schema::field(...)`.
export inline constexpr field_flags default_value = field_flags::default_value;
export inline constexpr field_flags skip_if_null  = field_flags::skip_if_null;
export inline constexpr field_flags read_only     = field_flags::read_only;
export inline constexpr field_flags write_only    = field_flags::write_only;

/// @brief Максимально допустимая глубина вложенности объектов и массивов при сериализации и десериализации.
export inline constexpr std::size_t max_recursion_depth = 64;


/// @brief Дескриптор одного поля DTO, связывающий строковое имя ключа в документе
///        с указателем на член C++ структуры, флагами сериализации и списком валидаторов.
/// @tparam Owner Тип владеющей структуры DTO.
/// @tparam Member Тип поля структуры.
/// @tparam Validators Типы валидаторов, применяемых к значению поля после десериализации.
export
template <typename Owner, typename Member, typename... Validators>
struct field_descriptor {
  std::string_view          name;
  Member Owner::*           member;
  field_flags               flags = field_flags::none;
  std::tuple<Validators...> validators{};
};


/// @brief Создаёт дескриптор поля с явными флагами `field_flags` и опциональными валидаторами.
/// @tparam Owner Тип владеющей структуры DTO.
/// @tparam Member Тип поля структуры.
/// @tparam Validators Типы валидаторов (например, `range(...)`, `min_len(...)`, `regex(...)`, `validate(...)`).
/// @param name Имя ключа в JSON / YAML объекте.
/// @param member Указатель на член структуры (`&MyDto::field`).
/// @param flags Комбинация модификаторов `field_flags`.
/// @param validators Произвольное количество валидаторов поля.
export
template <typename Owner, typename Member, typename... Validators>
constexpr field_descriptor<Owner, Member, Validators...> field(
  std::string_view name,
  Member Owner::* member,
  field_flags flags,
  Validators... validators
) noexcept {
  return field_descriptor<Owner, Member, Validators...>{
    .name = name,
    .member = member,
    .flags = flags,
    .validators = std::make_tuple(std::move(validators)...),
  };
}


/// @brief Создаёт обязательный дескриптор поля (`field_flags::none`) с опциональными валидаторами.
/// @tparam Owner Тип владеющей структуры DTO.
/// @tparam Member Тип поля структуры.
/// @tparam Validators Типы валидаторов (например, `range(...)`, `min_len(...)`, `regex(...)`, `validate(...)`).
/// @param name Имя ключа в JSON / YAML объекте.
/// @param member Указатель на член структуры (`&MyDto::field`).
/// @param validators Произвольное количество валидаторов поля.
export
template <typename Owner, typename Member, typename... Validators>
requires (sizeof...(Validators) == 0 || !std::same_as<std::tuple_element_t<0, std::tuple<Validators...>>, field_flags>)
constexpr field_descriptor<Owner, Member, Validators...> field(
  std::string_view name,
  Member Owner::* member,
  Validators... validators
) noexcept {
  return field_descriptor<Owner, Member, Validators...>{
    .name = name,
    .member = member,
    .flags = field_flags::none,
    .validators = std::make_tuple(std::move(validators)...),
  };
}


/// @brief Точка кастомизации схемы пользовательской структуры `T`.
///
/// Определите специализацию `descriptor<T>` со статическим кортежем `fields = std::make_tuple(field(...), ...)`,
/// чтобы включить Zero-DOM сериализацию и десериализацию в JSON, YAML и других форматах.
export
template <typename T>
struct descriptor {
  static constexpr bool is_specialized = false;
};


/// @brief Концепт структуры, для которой определена схема `conserv::schema::descriptor<T>`.
export
template <typename T>
concept has_descriptor = requires {
  descriptor<std::remove_cvref_t<T>>::fields;
};


/// @brief Концепт структуры, для которой в `descriptor<T>` определён статический метод
///        кросс-полевой валидации `validate(const T&)`.
export
template <typename T>
concept has_object_validator = has_descriptor<T> && requires(const std::remove_cvref_t<T>& obj) {
  descriptor<std::remove_cvref_t<T>>::validate(obj);
};


/// @brief Точка кастомизации строкового отображения перечислений `enum class E`.
///
/// Определите специализацию `enum_mapping<E>` со статическим массивом `entries` из пар `{E::val, "name"}`.
export
template <typename E>
struct enum_mapping {
  static constexpr bool is_specialized = false;
};


/// @brief Концепт перечисления, для которого определена таблица `conserv::schema::enum_mapping<E>`.
export
template <typename E>
concept has_enum_mapping = std::is_enum_v<std::remove_cvref_t<E>> && requires {
  enum_mapping<std::remove_cvref_t<E>>::entries;
};


/// @brief Единая точка кастомизации сериализации и десериализации для любых типов `T`
///        (как встроенных в `conserv.schema`, так и пользовательских) поверх `push_writer` и `pull_reader`.
///
/// Специализация `codec<T>` должна предоставлять статические методы:
/// - `template <push_writer Writer> static void serialize(Writer&, const T&, std::size_t depth = 0);`
/// - `template <pull_reader Reader> static T deserialize(Reader&, std::size_t depth = 0);` (для десериализуемых типов)
/// а также опциональные потоковые методы `serialize_to` и `deserialize_from` для составных типов.
export
template <typename T, typename Enable = void>
struct codec;


/// @brief Концепт валидатора значения поля типа `Member`.
///
/// Валидатор может возвращать:
/// - `bool` (`true` — валидно, `false` — ошибка);
/// - `std::optional<std::string_view>` / `std::optional<std::string>` (`std::nullopt` — валидно, строка — текст ошибки);
/// - `void` (выбрасывает `field_validation_error` сам при нарушении).
export
template <typename V, typename Member>
concept field_validator = requires(const V& v, const Member& m) {
  v(m);
};


/// @brief Концепт Push-райтера: запись токенов в буфер синхронна,
///        а сброс накопленного чанка (`flush()`, 8 КБ) асинхронен.
export
template <typename W>
concept push_writer = requires(W& w, const W& cw, bool b, std::int64_t i, double d, std::string_view sv) {
  { w.write_null() } -> std::same_as<void>;
  { w.write_bool(b) } -> std::same_as<void>;
  { w.write_int(i) } -> std::same_as<void>;
  { w.write_double(d) } -> std::same_as<void>;
  { w.write_string(sv) } -> std::same_as<void>;
  { w.begin_array() } -> std::same_as<void>;
  { w.end_array() } -> std::same_as<void>;
  { w.begin_object() } -> std::same_as<void>;
  { w.write_key(sv) } -> std::same_as<void>;
  { w.end_object() } -> std::same_as<void>;
  { cw.needs_flush() } -> std::same_as<bool>;
  { w.flush() } -> std::same_as<awaitable<void>>;
};


/// @brief Концепт Pull-ридера: чтение токенов из скользящего буфера синхронно,
///        а дозагрузка очередного чанка (`refill()`) асинхронна.
export
template <typename R>
concept pull_reader = requires(R& r, const R& cr) {
  { cr.needs_refill() } -> std::same_as<bool>;
  { r.refill() } -> std::same_as<awaitable<void>>;
  { r.peek() } -> std::same_as<token_kind>;
  { r.consume_null() } -> std::same_as<void>;
  { r.read_bool() } -> std::same_as<bool>;
  { r.read_int() } -> std::same_as<std::int64_t>;
  { r.read_double() } -> std::same_as<double>;
  { r.read_string() } -> std::same_as<std::string>;
  { r.begin_array() } -> std::same_as<void>;
  { r.end_array() } -> std::same_as<void>;
  { r.begin_object() } -> std::same_as<void>;
  { r.read_key() } -> std::same_as<std::string>;
  { r.end_object() } -> std::same_as<void>;
  { r.skip_value() } -> std::same_as<void>;
};


/// @brief Концепт типа `T`, имеющего специализацию `codec<T>` с синхронной сериализацией.
export
template <typename T, typename Writer>
concept has_serializer = push_writer<Writer> && requires(Writer& w, const std::remove_cvref_t<T>& v, std::size_t d) {
  { codec<std::remove_cvref_t<T>>::serialize(w, v, d) } -> std::same_as<void>;
};


/// @brief Концепт типа `T`, имеющего специализацию `codec<T>` с синхронной десериализацией.
export
template <typename T, typename Reader>
concept has_deserializer = pull_reader<Reader> && requires(Reader& r, std::size_t d) {
  { codec<std::remove_cvref_t<T>>::deserialize(r, d) } -> std::same_as<std::remove_cvref_t<T>>;
};


/// @brief Синхронно сериализует объект C++ `T` в `push_writer` без промежуточного DOM и без корутин.
/// @param writer Целевой писатель формата (`json::writer`, `yaml::writer` и др.).
/// @param val Сериализуемое значение.
/// @param depth Текущая глубина рекурсии (защита от переполнения стека по `max_recursion_depth`).
/// @throws conserv::schema::schema_error При превышении глубины вложенности или ошибке формата.
export
template <push_writer Writer, typename T>
void serialize_sync(Writer& writer, const T& val, std::size_t depth = 0) {
  if (depth > max_recursion_depth) {
    throw schema_error("maximum nesting depth exceeded during serialization");
  }
  using U = std::remove_cvref_t<T>;
  static_assert(has_serializer<U, Writer>, "Type T has no conserv::schema::codec<T>::serialize specialization");
  codec<U>::serialize(writer, val, depth);
}


/// @brief Асинхронно сериализует объект C++ `T` в потоковый `push_writer` без промежуточного DOM.
///
/// Выполняет запись полей в буфер синхронно и приостанавливается (`co_await writer.flush()`)
/// только при заполнении очередного чанка (8 КБ).
///
/// @param writer Потоковый писатель формата.
/// @param val Сериализуемое значение.
/// @param depth Текущая глубина рекурсии.
/// @throws conserv::schema::schema_error При превышении глубины вложенности или ошибке формата.
export
template <push_writer Writer, typename T>
awaitable<void> serialize_to(Writer& writer, const T& val, std::size_t depth = 0) {
  if (depth > max_recursion_depth) {
    throw schema_error("maximum nesting depth exceeded during serialization");
  }
  using U = std::remove_cvref_t<T>;
  static_assert(has_serializer<U, Writer>, "Type T has no conserv::schema::codec<T>::serialize specialization");

  if constexpr (requires { { codec<U>::serialize_to(writer, val, depth) } -> std::same_as<awaitable<void>>; }) {
    co_await codec<U>::serialize_to(writer, val, depth);
  } else {
    codec<U>::serialize(writer, val, depth);
    if (writer.needs_flush()) {
      co_await writer.flush();
    }
  }
}


/// @brief Синхронно десериализует целевой C++ тип `T` из `pull_reader` без промежуточного DOM и без корутин.
///
/// @tparam T Целевой C++ тип.
/// @param reader Источник токенов формата (`json::reader`, `yaml::reader` и др.).
/// @param depth Текущая глубина рекурсии.
/// @return Восстановленный экземпляр `T`.
/// @throws conserv::schema::type_mismatch_error При несовместимом типе токена или переполнении диапазона.
/// @throws conserv::schema::missing_field_error При отсутствии обязательного поля.
/// @throws conserv::schema::field_validation_error При нарушении любого из декларативных валидаторов отдельного поля.
/// @throws conserv::schema::validation_error При нарушении кросс-полевого валидатора структуры `descriptor<T>::validate`.
export
template <typename T, pull_reader Reader>
T deserialize_sync(Reader& reader, std::size_t depth = 0) {
  if (depth > max_recursion_depth) {
    throw schema_error("maximum nesting depth exceeded during deserialization");
  }
  using U = std::remove_cvref_t<T>;
  static_assert(has_deserializer<U, Reader>, "Type T has no conserv::schema::codec<T>::deserialize specialization");
  return codec<U>::deserialize(reader, depth);
}


/// @brief Асинхронно десериализует целевой C++ тип `T` из потокового `pull_reader` без промежуточного DOM.
///
/// Читает токены из скользящего буфера синхронно и приостанавливается (`co_await reader.refill()`)
/// только при исчерпании очередного чанка входного потока.
///
/// @tparam T Целевой C++ тип.
/// @param reader Потоковый ридер формата.
/// @param depth Текущая глубина рекурсии.
/// @return Восстановленный экземпляр `T`.
/// @throws conserv::schema::type_mismatch_error При несовместимом типе токена или переполнении диапазона.
/// @throws conserv::schema::missing_field_error При отсутствии обязательного поля.
/// @throws conserv::schema::field_validation_error При нарушении любого из декларативных валидаторов отдельного поля.
/// @throws conserv::schema::validation_error При нарушении кросс-полевого валидатора структуры `descriptor<T>::validate`.
export
template <typename T, pull_reader Reader>
awaitable<T> deserialize_from(Reader& reader, std::size_t depth = 0) {
  if (depth > max_recursion_depth) {
    throw schema_error("maximum nesting depth exceeded during deserialization");
  }
  using U = std::remove_cvref_t<T>;
  static_assert(has_deserializer<U, Reader>, "Type T has no conserv::schema::codec<T>::deserialize specialization");

  if (reader.needs_refill()) {
    co_await reader.refill();
  }

  if constexpr (requires { { codec<U>::deserialize_from(reader, depth) } -> std::same_as<awaitable<U>>; }) {
    co_return co_await codec<U>::deserialize_from(reader, depth);
  } else {
    co_return codec<U>::deserialize(reader, depth);
  }
}


namespace detail {


template <typename T>
bool is_null_value(const T& val) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::same_as<U, std::nullptr_t>) {
    return true;
  } else if constexpr (is_specialization_v<U, std::optional>) {
    return !val.has_value();
  } else if constexpr (is_specialization_v<U, std::unique_ptr> || is_specialization_v<U, std::shared_ptr>) {
    return val == nullptr;
  } else {
    return false;
  }
}


template <typename V, typename T>
void invoke_field_validator(std::string_view field_name, const V& validator, const T& val) {
  using ret_t = std::invoke_result_t<const V&, const T&>;

  if constexpr (std::same_as<ret_t, bool>) {
    if (!validator(val)) {
      throw field_validation_error(field_name, "constraint check failed");
    }
  } else if constexpr (is_specialization_v<std::remove_cvref_t<ret_t>, std::optional>) {
    if (auto err = validator(val)) {
      throw field_validation_error(field_name, *err);
    }
  } else {
    validator(val);
  }
}


template <typename T, typename... Vs>
void run_field_validators(std::string_view field_name, const T& member_val, const std::tuple<Vs...>& validators) {
  if constexpr (sizeof...(Vs) > 0) {
    using U = std::remove_cvref_t<T>;
    if constexpr (is_specialization_v<U, std::optional>) {
      if (!member_val.has_value()) {
        return;
      }
      std::apply([&](const auto&... v) {
        (invoke_field_validator(field_name, v, *member_val), ...);
      }, validators);
    } else if constexpr (is_specialization_v<U, std::unique_ptr> || is_specialization_v<U, std::shared_ptr>) {
      if (member_val == nullptr) {
        return;
      }
      std::apply([&](const auto&... v) {
        (invoke_field_validator(field_name, v, *member_val), ...);
      }, validators);
    } else {
      std::apply([&](const auto&... v) {
        (invoke_field_validator(field_name, v, member_val), ...);
      }, validators);
    }
  }
}


template <has_descriptor U>
void validate_object(const U& instance) {
  std::apply([&](const auto&... field_desc) {
    (run_field_validators(field_desc.name, instance.*(field_desc.member), field_desc.validators), ...);
  }, descriptor<U>::fields);

  if constexpr (has_object_validator<U>) {
    using ret_t = decltype(descriptor<U>::validate(instance));
    if constexpr (std::same_as<ret_t, bool>) {
      if (!descriptor<U>::validate(instance)) {
        throw validation_error("object constraint check failed");
      }
    } else if constexpr (is_specialization_v<std::remove_cvref_t<ret_t>, std::optional>) {
      if (auto err = descriptor<U>::validate(instance)) {
        throw validation_error(*err);
      }
    } else {
      descriptor<U>::validate(instance);
    }
  }
}


} // namespace detail


/// @brief Кодек для `std::nullptr_t` (только сериализация в `null`).
export
template <>
struct codec<std::nullptr_t> {
  template <push_writer Writer>
  static void serialize(Writer& writer, std::nullptr_t, std::size_t = 0) {
    writer.write_null();
  }
};


/// @brief Кодек для логического типа `bool`.
export
template <>
struct codec<bool> {
  template <push_writer Writer>
  static void serialize(Writer& writer, bool val, std::size_t = 0) {
    writer.write_bool(val);
  }

  template <pull_reader Reader>
  static bool deserialize(Reader& reader, std::size_t = 0) {
    return reader.read_bool();
  }
};


/// @brief Кодек для целочисленных типов (кроме `bool`) с проверкой попадания в диапазон `T`.
export
template <std::integral T>
requires (!std::same_as<T, bool>)
struct codec<T> {
  template <push_writer Writer>
  static void serialize(Writer& writer, T val, std::size_t = 0) {
    writer.write_int(static_cast<std::int64_t>(val));
  }

  template <pull_reader Reader>
  static T deserialize(Reader& reader, std::size_t = 0) {
    const std::int64_t iv = reader.read_int();
    if (!std::in_range<T>(iv)) {
      throw type_mismatch_error(std::format("integer value {} out of target range", iv));
    }
    return static_cast<T>(iv);
  }
};


/// @brief Кодек для чисел с плавающей точкой (`float`, `double`, `long double`).
export
template <std::floating_point T>
struct codec<T> {
  template <push_writer Writer>
  static void serialize(Writer& writer, T val, std::size_t = 0) {
    writer.write_double(static_cast<double>(val));
  }

  template <pull_reader Reader>
  static T deserialize(Reader& reader, std::size_t = 0) {
    return static_cast<T>(reader.read_double());
  }
};


/// @brief Кодек для строкового типа `std::string`.
export
template <>
struct codec<std::string> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const std::string& val, std::size_t = 0) {
    writer.write_string(val);
  }

  template <pull_reader Reader>
  static std::string deserialize(Reader& reader, std::size_t = 0) {
    return reader.read_string();
  }
};


/// @brief Кодек для невладеющего представления строки `std::string_view` (только сериализация).
export
template <>
struct codec<std::string_view> {
  template <push_writer Writer>
  static void serialize(Writer& writer, std::string_view val, std::size_t = 0) {
    writer.write_string(val);
  }
};


/// @brief Кодек для идентификаторов `conserv::uuid` (строковое представление RFC 9562).
export
template <>
struct codec<uuid> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const uuid& val, std::size_t = 0) {
    writer.write_string(val.to_string());
  }

  template <pull_reader Reader>
  static uuid deserialize(Reader& reader, std::size_t = 0) {
    const std::string s = reader.read_string();
    if (auto parsed = uuid::parse(s)) {
      return *parsed;
    }
    throw type_mismatch_error(std::format("invalid UUID string: '{}'", s));
  }
};


/// @brief Кодек для календарных дат `std::chrono::year_month_day` в формате ISO-8601 (`YYYY-MM-DD`).
export
template <>
struct codec<std::chrono::year_month_day> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const std::chrono::year_month_day& val, std::size_t = 0) {
    if (!val.ok()) {
      throw schema_error("invalid calendar date (year_month_day)");
    }
    writer.write_string(std::format("{:%F}", val));
  }

  template <pull_reader Reader>
  static std::chrono::year_month_day deserialize(Reader& reader, std::size_t = 0) {
    using namespace std::chrono;
    const std::string s = reader.read_string();
    int yr = 0, mo = 0, dy = 0;
    auto parse_part = [](std::string_view sv, int& out) noexcept -> bool {
      auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), out);
      return ec == std::errc{} && ptr == sv.data() + sv.size();
    };
    if (s.size() == 10 && s[4] == '-' && s[7] == '-' &&
        parse_part(std::string_view{s}.substr(0, 4), yr) &&
        parse_part(std::string_view{s}.substr(5, 2), mo) &&
        parse_part(std::string_view{s}.substr(8, 2), dy)) {
      year_month_day ymd{year{yr}, month{static_cast<unsigned>(mo)}, day{static_cast<unsigned>(dy)}};
      if (ymd.ok()) {
        return ymd;
      }
    }
    throw type_mismatch_error(std::format("invalid ISO-8601 date string: '{}'", s));
  }
};


/// @brief Кодек для перечислений `enum class E` со специализацией `enum_mapping<E>`.
export
template <has_enum_mapping E>
struct codec<E> {
  template <push_writer Writer>
  static void serialize(Writer& writer, E val, std::size_t = 0) {
    for (const auto& [enum_val, name] : enum_mapping<E>::entries) {
      if (enum_val == val) {
        writer.write_string(name);
        return;
      }
    }
    throw schema_error("unmapped enum value during serialization");
  }

  template <pull_reader Reader>
  static E deserialize(Reader& reader, std::size_t = 0) {
    const std::string s = reader.read_string();
    for (const auto& [enum_val, name] : enum_mapping<E>::entries) {
      if (name == s) {
        return enum_val;
      }
    }
    throw type_mismatch_error(std::format("unknown enum string value: '{}'", s));
  }
};


/// @brief Кодек для опциональных значений `std::optional<T>`.
export
template <typename T>
struct codec<std::optional<T>> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const std::optional<T>& val, std::size_t depth = 0) {
    if (!val.has_value()) {
      writer.write_null();
    } else {
      serialize_sync(writer, *val, depth + 1);
    }
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const std::optional<T>& val, std::size_t depth = 0) {
    if (!val.has_value()) {
      writer.write_null();
      if (writer.needs_flush()) {
        co_await writer.flush();
      }
    } else {
      co_await conserv::schema::serialize_to(writer, *val, depth + 1);
    }
  }

  template <pull_reader Reader>
  static std::optional<T> deserialize(Reader& reader, std::size_t depth = 0) {
    if (reader.peek() == token_kind::null_val) {
      reader.consume_null();
      return std::nullopt;
    }
    return deserialize_sync<T>(reader, depth + 1);
  }

  template <pull_reader Reader>
  static awaitable<std::optional<T>> deserialize_from(Reader& reader, std::size_t depth = 0) {
    if (reader.peek() == token_kind::null_val) {
      reader.consume_null();
      co_return std::nullopt;
    }
    co_return co_await conserv::schema::deserialize_from<T>(reader, depth + 1);
  }
};


/// @brief Кодек для уникальных умных указателей `std::unique_ptr<T>` (поддерживает рекурсивные структуры).
export
template <typename T>
struct codec<std::unique_ptr<T>> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const std::unique_ptr<T>& val, std::size_t depth = 0) {
    if (!val) {
      writer.write_null();
    } else {
      serialize_sync(writer, *val, depth + 1);
    }
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const std::unique_ptr<T>& val, std::size_t depth = 0) {
    if (!val) {
      writer.write_null();
      if (writer.needs_flush()) {
        co_await writer.flush();
      }
    } else {
      co_await conserv::schema::serialize_to(writer, *val, depth + 1);
    }
  }

  template <pull_reader Reader>
  static std::unique_ptr<T> deserialize(Reader& reader, std::size_t depth = 0) {
    if (reader.peek() == token_kind::null_val) {
      reader.consume_null();
      return nullptr;
    }
    return std::make_unique<T>(deserialize_sync<T>(reader, depth + 1));
  }

  template <pull_reader Reader>
  static awaitable<std::unique_ptr<T>> deserialize_from(Reader& reader, std::size_t depth = 0) {
    if (reader.peek() == token_kind::null_val) {
      reader.consume_null();
      co_return nullptr;
    }
    co_return std::make_unique<T>(co_await conserv::schema::deserialize_from<T>(reader, depth + 1));
  }
};


/// @brief Кодек для разделяемых умных указателей `std::shared_ptr<T>` (поддерживает рекурсивные структуры).
export
template <typename T>
struct codec<std::shared_ptr<T>> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const std::shared_ptr<T>& val, std::size_t depth = 0) {
    if (!val) {
      writer.write_null();
    } else {
      serialize_sync(writer, *val, depth + 1);
    }
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const std::shared_ptr<T>& val, std::size_t depth = 0) {
    if (!val) {
      writer.write_null();
      if (writer.needs_flush()) {
        co_await writer.flush();
      }
    } else {
      co_await conserv::schema::serialize_to(writer, *val, depth + 1);
    }
  }

  template <pull_reader Reader>
  static std::shared_ptr<T> deserialize(Reader& reader, std::size_t depth = 0) {
    if (reader.peek() == token_kind::null_val) {
      reader.consume_null();
      return nullptr;
    }
    return std::make_shared<T>(deserialize_sync<T>(reader, depth + 1));
  }

  template <pull_reader Reader>
  static awaitable<std::shared_ptr<T>> deserialize_from(Reader& reader, std::size_t depth = 0) {
    if (reader.peek() == token_kind::null_val) {
      reader.consume_null();
      co_return nullptr;
    }
    co_return std::make_shared<T>(co_await conserv::schema::deserialize_from<T>(reader, depth + 1));
  }
};


/// @brief Кодек для динамических массивов `std::vector<T>`.
export
template <typename T, typename Alloc>
struct codec<std::vector<T, Alloc>> {
  using vec_type = std::vector<T, Alloc>;

  template <push_writer Writer>
  static void serialize(Writer& writer, const vec_type& vec, std::size_t depth = 0) {
    writer.begin_array();
    for (const auto& item : vec) {
      serialize_sync(writer, item, depth + 1);
    }
    writer.end_array();
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const vec_type& vec, std::size_t depth = 0) {
    writer.begin_array();
    for (const auto& item : vec) {
      co_await conserv::schema::serialize_to(writer, item, depth + 1);
      if (writer.needs_flush()) {
        co_await writer.flush();
      }
    }
    writer.end_array();
  }

  template <pull_reader Reader>
  static vec_type deserialize(Reader& reader, std::size_t depth = 0) {
    reader.begin_array();
    vec_type vec;
    while (reader.peek() != token_kind::array_end) {
      vec.push_back(deserialize_sync<T>(reader, depth + 1));
    }
    reader.end_array();
    return vec;
  }

  template <pull_reader Reader>
  static awaitable<vec_type> deserialize_from(Reader& reader, std::size_t depth = 0) {
    reader.begin_array();
    vec_type vec;
    while (true) {
      if (reader.needs_refill()) {
        co_await reader.refill();
      }
      if (reader.peek() == token_kind::array_end) {
        break;
      }
      vec.push_back(co_await conserv::schema::deserialize_from<T>(reader, depth + 1));
    }
    reader.end_array();
    co_return vec;
  }
};


/// @brief Кодек для ассоциативных словарей `std::map<std::string, V>`.
export
template <typename V, typename Compare, typename Alloc>
struct codec<std::map<std::string, V, Compare, Alloc>> {
  using map_type = std::map<std::string, V, Compare, Alloc>;

  template <push_writer Writer>
  static void serialize(Writer& writer, const map_type& map, std::size_t depth = 0) {
    writer.begin_object();
    for (const auto& [k, elem] : map) {
      writer.write_key(k);
      serialize_sync(writer, elem, depth + 1);
    }
    writer.end_object();
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const map_type& map, std::size_t depth = 0) {
    writer.begin_object();
    for (const auto& [k, elem] : map) {
      writer.write_key(k);
      co_await conserv::schema::serialize_to(writer, elem, depth + 1);
      if (writer.needs_flush()) {
        co_await writer.flush();
      }
    }
    writer.end_object();
  }

  template <pull_reader Reader>
  static map_type deserialize(Reader& reader, std::size_t depth = 0) {
    reader.begin_object();
    map_type result;
    while (reader.peek() != token_kind::object_end) {
      std::string key = reader.read_key();
      V val = deserialize_sync<V>(reader, depth + 1);
      result.insert_or_assign(std::move(key), std::move(val));
    }
    reader.end_object();
    return result;
  }

  template <pull_reader Reader>
  static awaitable<map_type> deserialize_from(Reader& reader, std::size_t depth = 0) {
    reader.begin_object();
    map_type result;
    while (true) {
      if (reader.needs_refill()) {
        co_await reader.refill();
      }
      if (reader.peek() == token_kind::object_end) {
        break;
      }
      std::string key = reader.read_key();
      V val = co_await conserv::schema::deserialize_from<V>(reader, depth + 1);
      result.insert_or_assign(std::move(key), std::move(val));
    }
    reader.end_object();
    co_return result;
  }
};


/// @brief Кодек для пользовательских DTO-структур со специализацией `descriptor<T>`.
export
template <has_descriptor T>
struct codec<T> {
  template <push_writer Writer>
  static void serialize(Writer& writer, const T& val, std::size_t depth = 0) {
    writer.begin_object();
    std::apply([&](const auto&... field_desc) {
      ([&]() {
        if (has_flag(field_desc.flags, field_flags::read_only)) {
          return;
        }
        const auto& member_val = val.*(field_desc.member);
        if (has_flag(field_desc.flags, field_flags::skip_if_null) && detail::is_null_value(member_val)) {
          return;
        }
        writer.write_key(field_desc.name);
        serialize_sync(writer, member_val, depth + 1);
      }(), ...);
    }, descriptor<T>::fields);
    writer.end_object();
  }

  template <push_writer Writer>
  static awaitable<void> serialize_to(Writer& writer, const T& val, std::size_t depth = 0) {
    writer.begin_object();
    co_await [&]<std::size_t... Is>(std::index_sequence<Is...>) -> awaitable<void> {
      ((co_await [&]() -> awaitable<void> {
        const auto& field_desc = std::get<Is>(descriptor<T>::fields);
        if (has_flag(field_desc.flags, field_flags::read_only)) {
          co_return;
        }
        const auto& member_val = val.*(field_desc.member);
        if (has_flag(field_desc.flags, field_flags::skip_if_null) && detail::is_null_value(member_val)) {
          co_return;
        }
        writer.write_key(field_desc.name);
        co_await conserv::schema::serialize_to(writer, member_val, depth + 1);
        if (writer.needs_flush()) {
          co_await writer.flush();
        }
      }()), ...);
    }(std::make_index_sequence<std::tuple_size_v<decltype(descriptor<T>::fields)>>{});
    writer.end_object();
  }

  template <pull_reader Reader>
  static T deserialize(Reader& reader, std::size_t depth = 0) {
    constexpr std::size_t field_count = std::tuple_size_v<decltype(descriptor<T>::fields)>;
    std::array<bool, field_count> seen{};
    T instance{};

    reader.begin_object();
    while (reader.peek() != token_kind::object_end) {
      const std::string key = reader.read_key();
      bool matched = false;

      [&]<std::size_t... Is>(std::index_sequence<Is...>) {
        (([&]() {
          if (matched) {
            return;
          }
          const auto& field_desc = std::get<Is>(descriptor<T>::fields);
          if (field_desc.name == key) {
            matched = true;
            seen[Is] = true;
            if (has_flag(field_desc.flags, field_flags::write_only)) {
              reader.skip_value();
            } else {
              using member_t = std::remove_cvref_t<decltype(instance.*(field_desc.member))>;
              instance.*(field_desc.member) = deserialize_sync<member_t>(reader, depth + 1);
            }
          }
        }()), ...);
      }(std::make_index_sequence<field_count>{});

      if (!matched) {
        reader.skip_value();
      }
    }
    reader.end_object();

    check_missing_fields(seen);
    detail::validate_object(instance);
    return instance;
  }

  template <pull_reader Reader>
  static awaitable<T> deserialize_from(Reader& reader, std::size_t depth = 0) {
    constexpr std::size_t field_count = std::tuple_size_v<decltype(descriptor<T>::fields)>;
    std::array<bool, field_count> seen{};
    T instance{};

    reader.begin_object();
    while (true) {
      if (reader.needs_refill()) {
        co_await reader.refill();
      }
      if (reader.peek() == token_kind::object_end) {
        break;
      }

      const std::string key = reader.read_key();
      if (reader.needs_refill()) {
        co_await reader.refill();
      }

      bool matched = false;
      co_await [&]<std::size_t... Is>(std::index_sequence<Is...>) -> awaitable<void> {
        ((co_await [&]() -> awaitable<void> {
          if (matched) {
            co_return;
          }
          const auto& field_desc = std::get<Is>(descriptor<T>::fields);
          if (field_desc.name == key) {
            matched = true;
            seen[Is] = true;
            if (has_flag(field_desc.flags, field_flags::write_only)) {
              reader.skip_value();
            } else {
              using member_t = std::remove_cvref_t<decltype(instance.*(field_desc.member))>;
              instance.*(field_desc.member) = co_await conserv::schema::deserialize_from<member_t>(reader, depth + 1);
            }
          }
        }()), ...);
      }(std::make_index_sequence<field_count>{});

      if (!matched) {
        reader.skip_value();
      }
    }
    reader.end_object();

    check_missing_fields(seen);
    detail::validate_object(instance);
    co_return instance;
  }

private:
  template <std::size_t N>
  static void check_missing_fields(const std::array<bool, N>& seen) {
    [&]<std::size_t... Is>(std::index_sequence<Is...>) {
      (([&]() {
        if (seen[Is]) {
          return;
        }
        const auto& field_desc = std::get<Is>(descriptor<T>::fields);
        using member_t = std::remove_cvref_t<decltype(std::declval<T>().*(field_desc.member))>;
        if (has_flag(field_desc.flags, field_flags::default_value) ||
            has_flag(field_desc.flags, field_flags::read_only) ||
            has_flag(field_desc.flags, field_flags::write_only) ||
            is_specialization_v<member_t, std::optional> ||
            is_specialization_v<member_t, std::unique_ptr> ||
            is_specialization_v<member_t, std::shared_ptr>) {
          return;
        }
        throw missing_field_error(field_desc.name);
      }()), ...);
    }(std::make_index_sequence<N>{});
  }
};


} // namespace conserv::schema


