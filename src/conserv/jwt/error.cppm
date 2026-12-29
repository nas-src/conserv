export module conserv.jwt:error;

import conserv;


namespace conserv::jwt {


/// @brief Базовое исключение при разборе или проверке JWT.
export
class jwt_error : public runtime_error {
public:
  using runtime_error::runtime_error;
};


/// @brief Ошибка проверки криптографической подписи или несовпадения алгоритма.
export
class signature_error : public jwt_error {
public:
  using jwt_error::jwt_error;
};


/// @brief Ошибка истечения срока действия токена (`exp`) или раннего предъявления (`nbf`).
export
class token_expired_error : public jwt_error {
public:
  using jwt_error::jwt_error;
};


} // namespace conserv::jwt