export module conserv.tls:config;

import std;


namespace conserv::tls {


/// @brief Версия протокола TLS.
export
enum class tls_version {
  tls_1_2, ///< TLS 1.2.
  tls_1_3, ///< TLS 1.3.
};


/// @brief Режим проверки сертификата удалённой стороны.
export
enum class verify_mode {
  none,         ///< Проверка сертификата отключена.
  peer,         ///< Проверять сертификат, если он предъявлен удалённой стороной.
  require_peer, ///< Проверять сертификат и требовать его предъявления (mTLS на сервере).
};


/// @brief Конфигурация клиентского TLS-контекста.
export
struct client_config {
  /// @brief Доверенные CA-сертификаты в формате PEM (необязательно).
  std::string ca_bundle_pem;

  /// @brief Загружать ли системное хранилище доверенных CA.
  bool use_system_ca = true;

  /// @brief Режим проверки сертификата сервера.
  verify_mode verify = verify_mode::peer;

  /// @brief Цепочка клиентского сертификата для mTLS в формате PEM (необязательно).
  std::string certificate_chain_pem;

  /// @brief Приватный ключ клиентского сертификата в формате PEM (необязательно).
  std::string private_key_pem;

  /// @brief Пароль приватного ключа (пустая строка, если ключ без пароля).
  std::string private_key_password;

  /// @brief Минимальная допустимая версия TLS.
  tls_version min_version = tls_version::tls_1_2;

  /// @brief Максимальная допустимая версия TLS.
  tls_version max_version = tls_version::tls_1_3;

  /// @brief Список предлагаемых протоколов ALPN (например, `{"http/1.1"}`).
  std::vector<std::string> alpn_protocols;
};


/// @brief Конфигурация серверного TLS-контекста.
export
struct server_config {
  /// @brief Цепочка сертификата сервера в формате PEM (leaf + intermediates).
  std::string certificate_chain_pem;

  /// @brief Приватный ключ сервера в формате PEM.
  std::string private_key_pem;

  /// @brief Пароль приватного ключа (пустая строка, если ключ без пароля).
  std::string private_key_password;

  /// @brief Доверенные CA-сертификаты для проверки клиентских сертификатов в формате PEM.
  std::string ca_bundle_pem;

  /// @brief Загружать ли системное хранилище доверенных CA.
  bool use_system_ca = false;

  /// @brief Режим проверки клиентского сертификата (mTLS).
  verify_mode client_verify = verify_mode::none;

  /// @brief Минимальная допустимая версия TLS.
  tls_version min_version = tls_version::tls_1_2;

  /// @brief Максимальная допустимая версия TLS.
  tls_version max_version = tls_version::tls_1_3;

  /// @brief Список поддерживаемых протоколов ALPN (например, `{"http/1.1"}`).
  std::vector<std::string> alpn_protocols;
};


/// @brief Параметры клиентского TLS handshake для конкретного соединения.
export
struct client_options {
  /// @brief Проверять ли соответствие имени сервера сертификату.
  bool verify_hostname = true;

  /// @brief Имя сервера для SNI и проверки имени (DNS-имя или IP-адрес).
  ///
  /// Может быть пустым только при `verify_hostname = false`; в этом случае
  /// SNI не отправляется и проверка имени не выполняется.
  std::string server_name;
};


} // namespace conserv::tls
