export module conserv.jwt:error;

import conserv;


namespace conserv::jwt {


/// @brief Базовое исключение при разборе или проверке JWT.
export
class error : public runtime_error {
public:
  using runtime_error::runtime_error;
};


/// @brief Ошибка проверки криптографической подписи или несовпадения алгоритма.
export
class signature_error : public error {
public:
  using error::error;
};


/// @brief Ошибка истечения срока действия токена (`exp`) или раннего предъявления (`nbf`).
export
class token_expired_error : public error {
public:
  using error::error;
};


} // namespace conserv::jwt