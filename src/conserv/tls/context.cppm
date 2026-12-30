export module conserv.tls:context;

import std;
import :config;


namespace conserv::tls {
namespace detail {

class context_impl;

} // namespace detail


/// @brief Неизменяемый клиентский TLS-контекст (сертификаты, доверенные CA, ALPN).
///
/// Лёгкий копируемый handle над общим потокобезопасным состоянием backend'а.
/// Может переиспользоваться всеми клиентскими соединениями.
export
class client_context {
public:
  /// @brief Создаёт клиентский контекст из конфигурации.
  /// @param config Параметры TLS-контекста.
  /// @throws conserv::invalid_argument При некорректной конфигурации.
  /// @throws error При ошибке backend'а или разборе PEM.
  explicit client_context(client_config config);

  client_context(const client_context&) noexcept;
  client_context& operator=(const client_context&) noexcept;
  client_context(client_context&&) noexcept;
  client_context& operator=(client_context&&) noexcept;
  ~client_context();

private:
  friend class ssl_stream;

  std::shared_ptr<const detail::context_impl> impl_;
};


/// @brief Неизменяемый серверный TLS-контекст (сертификат, ключ, доверенные CA, ALPN).
///
/// Лёгкий копируемый handle над общим потокобезопасным состоянием backend'а.
/// Может переиспользоваться всеми серверными соединениями.
export
class server_context {
public:
  /// @brief Создаёт серверный контекст из конфигурации.
  /// @param config Параметры TLS-контекста.
  /// @throws conserv::invalid_argument При некорректной конфигурации.
  /// @throws error При ошибке backend'а или разборе PEM.
  explicit server_context(server_config config);

  server_context(const server_context&) noexcept;
  server_context& operator=(const server_context&) noexcept;
  server_context(server_context&&) noexcept;
  server_context& operator=(server_context&&) noexcept;
  ~server_context();

private:
  friend class ssl_stream;

  std::shared_ptr<const detail::context_impl> impl_;
};


} // namespace conserv::tls
