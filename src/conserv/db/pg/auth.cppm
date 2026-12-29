export module conserv.db.pg:auth;

import std;
import conserv;
import conserv.db;
import conserv.crypto;


namespace conserv::db::pg::detail {


/// @brief Машина состояний аутентификации SCRAM-SHA-256 (RFC 5802 / RFC 7677).
class scram_client {
public:
  explicit scram_client(std::string password);

  /// @brief Формирует сообщение `client-first-message` (`"n,,n=,r=<client_nonce>"`).
  std::string client_first_message();

  /// @brief Обрабатывает `server-first-message` и формирует `client-final-message` с доказательством `p=...`.
  std::string process_server_first(std::string_view server_first);

  /// @brief Проверяет подпись сервера `v=...` в `server-final-message`.
  /// @throws conserv::db::database_error Если подпись сервера не совпадает или сервер вернул ошибку `e=...`.
  void verify_server_final(std::string_view server_final) const;

private:
  std::string            password_;
  std::string            client_nonce_;
  std::string            client_first_bare_;
  crypto::sha256::digest server_signature_{};
};


} // namespace conserv::db::pg::detail
