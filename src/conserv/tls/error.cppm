export module conserv.tls:error;

import std;
import conserv;


namespace conserv::tls {


/// @brief Категория ошибки TLS-слоя.
export
enum class error_kind {
  protocol,            ///< Ошибка TLS-протокола.
  certificate,         ///< Ошибка проверки сертификата.
  hostname_mismatch,   ///< Несовпадение имени сервера с сертификатом.
  unexpected_eof,      ///< Обрыв транспорта без `close_notify`.
  configuration,       ///< Ошибка конфигурации TLS.
  backend_unavailable, ///< TLS-бэкенд не скомпилирован.
};


/// @brief Базовое исключение ошибок TLS-протокола, конфигурации и проверки сертификатов.
///
/// Для частых категорий предусмотрены подклассы (`certificate_error`,
/// `hostname_mismatch_error`, `unexpected_eof_error`,
/// `configuration_error`, `backend_unavailable_error`).
/// Код может как перехватывать конкретный тип, так и проверять `kind()`.
export
class error : public conserv::runtime_error {
public:
  /// @brief Создаёт TLS-исключение с указанной категорией.
  /// @param kind Категория ошибки.
  /// @param what Текстовое описание ошибки.
  /// @param loc Местоположение в исходном коде.
  error(
    error_kind kind,
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : conserv::runtime_error(what, loc)
    , kind_(kind) {
  }

  /// @brief Возвращает категорию ошибки.
  error_kind kind() const noexcept {
    return kind_;
  }

private:
  error_kind kind_;
};


/// @brief Ошибка проверки сертификата удалённой стороны (цепочка, срок действия, доверие CA).
export
class certificate_error : public error {
public:
  /// @brief Создаёт ошибку проверки сертификата.
  explicit certificate_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : error(error_kind::certificate, what, loc) {
  }

protected:
  certificate_error(
    error_kind kind,
    std::string_view what,
    std::source_location loc
  )
    : error(kind, what, loc) {
  }
};


/// @brief Ошибка несовпадения имени сервера (SNI/hostname) с сертификатом.
export
class hostname_mismatch_error : public certificate_error {
public:
  /// @brief Создаёт ошибку несовпадения hostname.
  explicit hostname_mismatch_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : certificate_error(error_kind::hostname_mismatch, what, loc) {
  }
};


/// @brief Ошибка неожиданного обрыва транспорта без `close_notify` (truncation attack).
export
class unexpected_eof_error : public error {
public:
  /// @brief Создаёт ошибку неожиданного EOF.
  explicit unexpected_eof_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : error(error_kind::unexpected_eof, what, loc) {
  }
};


/// @brief Ошибка конфигурации TLS (некорректный PEM, несовпадение ключа и сертификата и т.п.).
export
class configuration_error : public error {
public:
  /// @brief Создаёт ошибку конфигурации TLS.
  explicit configuration_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : error(error_kind::configuration, what, loc) {
  }
};


/// @brief Ошибка отсутствия скомпилированного TLS-бэкенда.
export
class backend_unavailable_error : public error {
public:
  /// @brief Создаёт ошибку недоступности TLS-бэкенда.
  explicit backend_unavailable_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : error(error_kind::backend_unavailable, what, loc) {
  }
};


} // namespace conserv::tls
