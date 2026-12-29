export module conserv.http.server:access_logger;

import std;
import conserv;
import conserv.log;
import :router;


namespace conserv::http::server {


/// @brief Настройки middleware логирования входящих HTTP-запросов.
export
struct access_logger_config {
  /// @brief Имя логгера в подсистеме `conserv.log`.
  std::string logger_name = "http.access";

  /// @brief Уровень логирования для успешных ответов (`1xx`, `2xx`, `3xx`).
  log::level success_level = log::level::info;

  /// @brief Уровень логирования для клиентских ошибок (`4xx`).
  log::level client_error_level = log::level::warn;

  /// @brief Уровень логирования для серверных ошибок (`5xx`).
  log::level server_error_level = log::level::error;

  /// @brief Список путей, для которых access-лог не записывается (например, `{"/health", "/metrics"}`).
  std::vector<std::string> skip_paths{};
};


/// @brief Создаёт middleware для автоматического логирования входящих HTTP-запросов,
///        статусов ответов и времени обработки через `conserv.log`.
///
/// @code
/// app.use(conserv::http::server::access_logger({
///   .skip_paths = {"/health"},
/// }));
/// @endcode
export
middleware_fn access_logger(access_logger_config config = {});


} // namespace conserv::http::server
