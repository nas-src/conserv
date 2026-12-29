export module conserv.amqp:types;

import std;
import conserv;

namespace conserv::amqp {


export struct field_value;

/// @brief Ассоциативная таблица типизированных атрибутов AMQP (`field-table`).
export
using field_table = std::map<std::string, field_value, std::less<>>;

/// @brief Типизированный массив элементов AMQP (`field-array`).
export
using field_array = std::vector<field_value>;

/// @brief Динамическое типизированное значение в таблицах и массивах AMQP 0-9-1.
export
struct field_value {
  using storage_type = std::variant<
    std::nullptr_t,
    bool,
    std::int8_t,
    std::uint8_t,
    std::int16_t,
    std::uint16_t,
    std::int32_t,
    std::uint32_t,
    std::int64_t,
    float,
    double,
    std::string,
    field_array,
    field_table,
    std::chrono::system_clock::time_point
  >;

  storage_type data{nullptr};

  field_value() noexcept = default;
  field_value(std::nullptr_t) noexcept : data(nullptr) {}
  field_value(bool v) noexcept : data(v) {}
  field_value(std::int8_t v) noexcept : data(v) {}
  field_value(std::uint8_t v) noexcept : data(v) {}
  field_value(std::int16_t v) noexcept : data(v) {}
  field_value(std::uint16_t v) noexcept : data(v) {}
  field_value(std::int32_t v) noexcept : data(v) {}
  field_value(std::uint32_t v) noexcept : data(v) {}
  field_value(std::int64_t v) noexcept : data(v) {}
  field_value(float v) noexcept : data(v) {}
  field_value(double v) noexcept : data(v) {}
  field_value(std::string v) noexcept : data(std::move(v)) {}
  field_value(std::string_view v) : data(std::string(v)) {}
  field_value(const char* v) : data(std::string(v)) {}
  field_value(field_array v) noexcept : data(std::move(v)) {}
  field_value(field_table v) noexcept : data(std::move(v)) {}
  field_value(std::chrono::system_clock::time_point v) noexcept : data(v) {}

  friend bool operator==(const field_value&, const field_value&) = default;
};


/// @brief Тип точки обмена (`Exchange`) в модели маршрутизации AMQP 0-9-1.
export
enum class exchange_type : std::uint8_t {
  direct,
  fanout,
  topic,
  headers,
};


/// @brief Режим сохранности сообщения на диске брокера.
export
enum class delivery_mode : std::uint8_t {
  transient  = 1, ///< В памяти брокера (не сохраняется при перезапуске).
  persistent = 2, ///< Сохраняется в журнал на диске (для durable-очередей).
};


/// @brief Стандартные свойства заголовка контента AMQP (`Basic` properties).
export
struct basic_properties {
  std::optional<std::string>                           content_type;
  std::optional<std::string>                           content_encoding;
  std::optional<field_table>                           headers;
  std::optional<delivery_mode>                         mode;
  std::optional<std::uint8_t>                          priority;
  std::optional<std::string>                           correlation_id;
  std::optional<std::string>                           reply_to;
  std::optional<std::string>                           expiration;
  std::optional<std::string>                           message_id;
  std::optional<std::chrono::system_clock::time_point> timestamp;
  std::optional<std::string>                           type;
  std::optional<std::string>                           user_id;
  std::optional<std::string>                           app_id;
};


/// @brief Входящее сообщение, доставленное брокером по подписке (`Basic.Deliver`).
export
struct delivery {
  std::string      consumer_tag;
  std::uint64_t    delivery_tag = 0;
  bool             redelivered = false;
  std::string      exchange;
  std::string      routing_key;
  basic_properties properties;
  std::string      body;
};


} // namespace conserv::amqp
