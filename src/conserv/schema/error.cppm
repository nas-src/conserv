export module conserv.schema:error;

import std;
import conserv;


namespace conserv::schema {


/// @brief Базовое исключение для всех ошибок сериализации, десериализации и валидации схем.
export
class schema_error : public runtime_error {
public:
  using runtime_error::runtime_error;
};


/// @brief Ошибка синтаксического разбора документа (JSON или YAML) с указанием позиции.
export
class parse_error : public schema_error {
public:
  parse_error(std::size_t line, std::size_t column, std::string_view message)
    : schema_error(std::format("parse error at {}:{}: {}", line, column, message))
    , line_(line)
    , column_(column) {
  }

  std::size_t line() const noexcept {
    return line_;
  }

  std::size_t column() const noexcept {
    return column_;
  }

private:
  std::size_t line_ = 1;
  std::size_t column_ = 1;
};


/// @brief Ошибка несоответствия типа узла при преобразовании `schema::value` в целевой C++ тип.
export
class type_mismatch_error : public schema_error {
public:
  using schema_error::schema_error;
};


/// @brief Ошибка отсутствия обязательного поля при десериализации объекта.
export
class missing_field_error : public schema_error {
public:
  explicit missing_field_error(std::string_view field_name)
    : schema_error(std::format("missing required field: '{}'", field_name))
    , field_name_(field_name) {
  }

  std::string_view field_name() const noexcept {
    return field_name_;
  }

private:
  std::string field_name_;
};


/// @brief Базовое исключение для всех ошибок бизнес-валидации DTO
///        (как на уровне всей структуры, так и на уровне отдельных полей).
export
class validation_error : public schema_error {
public:
  explicit validation_error(std::string_view reason)
    : schema_error(std::format("validation failed: {}", reason))
    , reason_(reason) {
  }

  /// @brief Возвращает текстовое описание причины нарушения правила валидации.
  std::string_view reason() const noexcept {
    return reason_;
  }

protected:
  validation_error(std::string full_message, std::string_view reason)
    : schema_error(std::move(full_message))
    , reason_(reason) {
  }

private:
  std::string reason_;
};


/// @brief Ошибка валидации конкретного поля DTO (содержит имя поля и причину).
export
class field_validation_error : public validation_error {
public:
  field_validation_error(std::string_view field_name, std::string_view reason)
    : validation_error(
        std::format("validation failed for field '{}': {}", field_name, reason),
        reason
      )
    , field_(field_name) {
  }

  /// @brief Возвращает имя поля DTO, не прошедшего валидацию.
  std::string_view field_name() const noexcept {
    return field_;
  }

private:
  std::string field_;
};


} // namespace conserv::schema
