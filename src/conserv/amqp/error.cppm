export module conserv.amqp:error;

import std;
import conserv;


namespace conserv::amqp {


/// @brief Базовое исключение протокола AMQP 0-9-1.
///
/// Хранит числовой код ответа брокера (`reply_code`, например `404 Not Found`
/// или `501 Frame Error`), текстовое описание причины (`reply_text`) и координаты
/// точки выброса исключения (`std::source_location`).
export
class amqp_error : public runtime_error {
public:
  /// @brief Создаёт исключение на основе кода и текста ответа AMQP-брокера.
  /// @param reply_code Код ошибки протокола AMQP 0-9-1.
  /// @param reply_text Текстовое описание ошибки от брокера.
  /// @param loc Координаты исходного кода в точке выброса исключения.
  amqp_error(
    std::uint16_t reply_code,
    std::string_view reply_text,
    std::source_location loc = std::source_location::current()
  )
    : runtime_error(std::format("AMQP error ({}): {}", reply_code, reply_text), loc)
    , reply_code_(reply_code)
    , reply_text_(reply_text) {
  }

  /// @brief Создаёт исключение с произвольным описанием клиентской или транспортной ошибки AMQP.
  /// @param what Текстовое описание ошибки.
  /// @param loc Координаты исходного кода в точке выброса исключения.
  explicit amqp_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : runtime_error(what, loc) {
  }

  /// @brief Возвращает числовой код ответа AMQP-брокера (`0`, если ошибка возникла локально).
  std::uint16_t reply_code() const noexcept { return reply_code_; }

  /// @brief Возвращает текстовое описание ответа AMQP-брокера.
  std::string_view reply_text() const noexcept { return reply_text_; }

private:
  std::uint16_t reply_code_ = 0;
  std::string   reply_text_;
};


/// @brief Исключение при ошибке аутентификации SASL (`403 Access Refused`) или
///        отказе в доступе к виртуальному хосту (`530 Not Allowed`).
export
class authentication_error : public amqp_error {
public:
  using amqp_error::amqp_error;
};


/// @brief Исключение при закрытии или аварийном обрыве AMQP-соединения (`Connection.Close`).
export
class connection_closed_error : public amqp_error {
public:
  using amqp_error::amqp_error;
};


/// @brief Исключение при закрытии логического AMQP-канала брокером или клиентом (`Channel.Close`).
export
class channel_closed_error : public amqp_error {
public:
  using amqp_error::amqp_error;
};


} // namespace conserv::amqp
