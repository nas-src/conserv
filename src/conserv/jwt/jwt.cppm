export module conserv.jwt;

export import :error;

import std;
import conserv;
import conserv.codec;
import conserv.crypto;
import conserv.schema;


namespace conserv::jwt {


/// @brief Поддерживаемые симметричные алгоритмы подписи JWS (RFC 7518 §3.2).
export
enum class algorithm : std::uint8_t {
  hs256, ///< HMAC с использованием SHA-256 (`"HS256"`)
  hs512  ///< HMAC с использованием SHA-512 (`"HS512"`)
};


/// @brief Настройки выпуска (подписи) JWT-токена.
export
struct sign_options {
  /// @brief Алгоритм подписи.
  algorithm alg = algorithm::hs512;

  /// @brief Необязательный идентификатор ключа (`kid`) в заголовке токена.
  std::optional<std::string> key_id{};
};


/// @brief Настройки проверки JWT-токена при декодировании.
export
struct verify_options {
  /// @brief Проверять ли криптографическую подпись и заголовок `alg` (по умолчанию `true`).
  bool verify_signature = true;

  /// @brief Ожидаемый алгоритм подписи (токен с другим `"alg"` будет отклонён).
  algorithm expected_alg = algorithm::hs512;

  /// @brief Проверять ли поля времени `exp` и `nbf`, если они присутствуют в payload.
  bool verify_time = true;

  /// @brief Допустимое расхождение часов (clock skew) при проверке `exp` и `nbf`.
  std::chrono::seconds leeway{30};

  /// @brief Текущее время для проверки `exp`/`nbf` (если не задано — берётся `std::chrono::system_clock::now()`).
  std::optional<std::chrono::system_clock::time_point> now{};

  /// @brief Ожидаемый издатель токена (`iss`). Если задан, должен точно совпадать с полем `"iss"`.
  std::optional<std::string> expected_issuer;

  /// @brief Ожидаемая аудитория (`aud`). Если задана, должна совпадать со строкой `"aud"` или входить в массив `"aud"`.
  std::optional<std::string> expected_audience;
};


namespace detail {


struct jwt_header {
  std::string                alg;
  std::string                typ = "JWT";
  std::optional<std::string> kid;
};


export
std::string compute_signature_b64url(
  algorithm alg,
  std::string_view secret,
  std::string_view signing_input
);

export
void validate_header_and_signature(
  std::string_view token,
  std::string_view secret,
  const verify_options& opts,
  std::string& out_payload_json
);

export
void validate_registered_claims(
  std::string_view payload_json,
  const verify_options& opts
);


} // namespace detail


/// @brief Кодирует и подписывает структуру `Claims` в строку формата `header.payload.signature`.
///
/// @tparam Claims Тип полезных данных (должен поддерживать `conserv.schema`, например через `schema::descriptor<Claims>` или `schema::value`).
/// @param claims Полезная нагрузка токена.
/// @param secret Секретный ключ для HMAC.
/// @param opts Параметры подписи (`HS256` / `HS512`, `kid`).
/// @return Готовый компактный JWT-токен (`JWS Compact Serialization`).
export
template <typename Claims>
std::string encode(
  const Claims& claims,
  std::string_view secret,
  const sign_options& opts = {}
) {
  if (secret.empty()) {
    throw invalid_argument("jwt secret key cannot be empty");
  }

  detail::jwt_header hdr{
    .alg = (opts.alg == algorithm::hs512) ? "HS512" : "HS256",
    .typ = "JWT",
    .kid = opts.key_id,
  };

  const std::string hdr_json = schema::json::encode(hdr);
  const std::string payload_json = schema::json::encode(claims);

  const std::string hdr_b64 = codec::base64::encode_url(hdr_json, false);
  const std::string payload_b64 = codec::base64::encode_url(payload_json, false);

  std::string token;
  token.reserve(hdr_b64.size() + payload_b64.size() + 90);
  token.append(hdr_b64);
  token.push_back('.');
  token.append(payload_b64);

  const std::string sig_b64 = detail::compute_signature_b64url(opts.alg, secret, token);
  token.push_back('.');
  token.append(sig_b64);
  return token;
}


/// @brief Проверяет подпись, заголовок и стандартные claims токена `token`, после чего декодирует payload в `Claims`.
///
/// @tparam Claims Целевой тип структуры claims (или `conserv::schema::value`).
/// @param token Строка JWT формата `header.payload.signature`.
/// @param secret Секретный ключ для проверки HMAC.
/// @param opts Параметры проверки (`expected_alg`, `leeway`, `expected_issuer`, `expected_audience`).
/// @return Десериализованный объект `Claims`.
/// @throws conserv::jwt::signature_error При неверной подписи или несовпадении алгоритма.
/// @throws conserv::jwt::token_expired_error При истечении `exp` или не наступившем `nbf`.
/// @throws conserv::jwt::jwt_error При нарушении формата токена или несовпадении `iss`/`aud`.
export
template <typename Claims>
Claims decode(
  std::string_view token,
  std::string_view secret,
  const verify_options& opts = {}
) {
  std::string payload_json;
  detail::validate_header_and_signature(token, secret, opts, payload_json);
  detail::validate_registered_claims(payload_json, opts);

  try {
    return schema::json::decode<Claims>(payload_json);
  } catch (const std::exception& ex) {
    throw jwt_error(std::format("failed to decode JWT claims: {}", ex.what()));
  }
}


} // namespace conserv::jwt


template <>
struct conserv::schema::descriptor<conserv::jwt::detail::jwt_header> {
  static constexpr auto fields = std::make_tuple(
    field("alg", &conserv::jwt::detail::jwt_header::alg),
    field("typ", &conserv::jwt::detail::jwt_header::typ, default_value),
    field("kid", &conserv::jwt::detail::jwt_header::kid, default_value | skip_if_null)
  );
};
