export module conserv.http:error;

import std;
import conserv;
import :status;


namespace conserv::http {


/// @brief Базовое исключение HTTP-обработчика, несущее код состояния ответа.
export
class http_error : public system_error {
public:
  http_error(
    http::status code,
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : system_error(std::errc::protocol_error, what, loc)
    , status_(code) {
  }

  /// @brief Возвращает HTTP-статус, соответствующий ошибке.
  http::status status() const noexcept {
    return status_;
  }

private:
  http::status status_;
};


/// @brief Исключение для некорректного HTTP-запроса (HTTP 400).
export
class bad_request_error : public http_error {
public:
  explicit bad_request_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : http_error(http::status::bad_request, what, loc) {
  }
};


/// @brief Исключение при превышении допустимого размера тела HTTP-запроса (HTTP 413).
export
class payload_too_large_error : public http_error {
public:
  explicit payload_too_large_error(
    std::string_view what,
    std::source_location loc = std::source_location::current()
  )
    : http_error(http::status::payload_too_large, what, loc) {
  }
};


} // namespace conserv::http