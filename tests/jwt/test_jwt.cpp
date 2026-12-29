#include <gtest/gtest.h>

import std;
import conserv;
import conserv.codec;
import conserv.schema;
import conserv.jwt;

namespace jwt    = conserv::jwt;
namespace schema = conserv::schema;
namespace b64    = conserv::codec::base64;


namespace {


struct sample_claims {
  std::string                 jti{};
  std::string                 sub{};
  std::optional<std::string>  iss{};
  std::optional<std::string>  aud{};
  std::optional<std::int64_t> iat{};
  std::optional<std::int64_t> nbf{};
  std::optional<std::int64_t> exp{};
  std::string                 role{};

  friend bool operator==(const sample_claims&, const sample_claims&) = default;
};


struct multi_aud_claims {
  std::string              sub;
  std::vector<std::string> aud;
};


} // namespace


template <>
struct conserv::schema::descriptor<sample_claims> {
  static constexpr auto fields = std::make_tuple(
    field("jti",  &sample_claims::jti,  default_value),
    field("sub",  &sample_claims::sub),
    field("iss",  &sample_claims::iss,  skip_if_null),
    field("aud",  &sample_claims::aud,  skip_if_null),
    field("iat",  &sample_claims::iat,  skip_if_null),
    field("nbf",  &sample_claims::nbf,  skip_if_null),
    field("exp",  &sample_claims::exp,  skip_if_null),
    field("role", &sample_claims::role, default_value)
  );
};


template <>
struct conserv::schema::descriptor<multi_aud_claims> {
  static constexpr auto fields = std::make_tuple(
    field("sub", &multi_aud_claims::sub),
    field("aud", &multi_aud_claims::aud)
  );
};


TEST(jwt_test, hs512_roundtrip_and_dynamic_value) {
  constexpr std::string_view secret = "super-secret-hs512-signing-key-2026";

  const sample_claims expected{
    .jti  = "b890ca20-e2bb-48c0-9d5c-bb2f43d08539",
    .sub  = "admin-service",
    .iss  = "auth-gateway",
    .aud  = "billing-api",
    .iat  = 1795524200,
    .role = "superuser",
  };

  jwt::sign_options s_opts{};
  s_opts.alg = jwt::algorithm::hs512;
  s_opts.key_id = "key-1";

  const std::string token = jwt::encode(expected, secret, s_opts);
  EXPECT_EQ(std::ranges::count(token, '.'), 2);

  jwt::verify_options v_opts{};
  v_opts.expected_alg = jwt::algorithm::hs512;
  v_opts.expected_issuer = "auth-gateway";
  v_opts.expected_audience = "billing-api";

  const auto decoded = jwt::decode<sample_claims>(token, secret, v_opts);
  EXPECT_EQ(decoded, expected);

  // Проверка декодирования в динамический schema::value
  jwt::verify_options dyn_opts{};
  dyn_opts.expected_alg = jwt::algorithm::hs512;

  const auto dyn = jwt::decode<schema::value>(token, secret, dyn_opts);
  EXPECT_TRUE(dyn.is_object());
  EXPECT_EQ(dyn["sub"].as<std::string_view>(), "admin-service");
  EXPECT_EQ(dyn["iat"].as<std::int64_t>(), 1795524200);
}


TEST(jwt_test, hs256_roundtrip) {
  constexpr std::string_view secret = "hs256-secret-key";

  const sample_claims expected{
    .sub  = "user-101",
    .role = "viewer",
  };

  jwt::sign_options s_opts{};
  s_opts.alg = jwt::algorithm::hs256;

  jwt::verify_options v_opts{};
  v_opts.expected_alg = jwt::algorithm::hs256;

  const std::string token = jwt::encode(expected, secret, s_opts);
  const auto decoded = jwt::decode<sample_claims>(token, secret, v_opts);
  EXPECT_EQ(decoded, expected);
}


TEST(jwt_test, rejects_wrong_secret_and_tampered_payload) {
  constexpr std::string_view secret = "correct-secret";
  const sample_claims claims{.sub = "alice", .role = "user"};

  jwt::sign_options s_opts{};
  s_opts.alg = jwt::algorithm::hs512;

  jwt::verify_options v_opts{};
  v_opts.expected_alg = jwt::algorithm::hs512;

  const std::string token = jwt::encode(claims, secret, s_opts);

  // Неверный ключ
  EXPECT_THROW(
    (void)jwt::decode<sample_claims>(token, "wrong-secret", v_opts),
    jwt::signature_error
  );

  // Подмена payload без пересчёта подписи
  const auto dot1 = token.find('.');
  const auto dot2 = token.find('.', dot1 + 1);
  const std::string forged_payload = b64::encode_url(R"({"sub":"alice","role":"admin"})", false);
  const std::string tampered_token = std::format("{}.{}.{}", token.substr(0, dot1), forged_payload, token.substr(dot2 + 1));

  EXPECT_THROW(
    (void)jwt::decode<sample_claims>(tampered_token, secret, v_opts),
    jwt::signature_error
  );
}


TEST(jwt_test, rejects_algorithm_mismatch_and_alg_none) {
  constexpr std::string_view secret = "shared-secret";
  const sample_claims claims{.sub = "bob"};

  jwt::sign_options hs256_sign{};
  hs256_sign.alg = jwt::algorithm::hs256;

  jwt::verify_options hs512_verify{};
  hs512_verify.expected_alg = jwt::algorithm::hs512;

  // Токен подписан HS256, но сервер ожидает HS512
  const std::string hs256_token = jwt::encode(claims, secret, hs256_sign);
  EXPECT_THROW(
    (void)jwt::decode<sample_claims>(hs256_token, secret, hs512_verify),
    jwt::signature_error
  );

  // Попытка подсунуть заголовок {"alg":"none","typ":"JWT"}
  const auto dot1 = hs256_token.find('.');
  const std::string none_hdr = b64::encode_url(R"({"alg":"none","typ":"JWT"})", false);
  const std::string none_token = std::format("{}{}", none_hdr, hs256_token.substr(dot1));

  EXPECT_THROW(
    (void)jwt::decode<sample_claims>(none_token, secret, hs512_verify),
    jwt::signature_error
  );
}


TEST(jwt_test, rejects_malformed_tokens_and_invalid_base64url) {
  constexpr std::string_view secret = "secret";

  EXPECT_THROW((void)jwt::decode<sample_claims>("", secret), jwt::jwt_error);
  EXPECT_THROW((void)jwt::decode<sample_claims>("only-one-part", secret), jwt::jwt_error);
  EXPECT_THROW((void)jwt::decode<sample_claims>("two.parts", secret), jwt::jwt_error);
  EXPECT_THROW((void)jwt::decode<sample_claims>("a.b.c.d", secret), jwt::jwt_error);
  EXPECT_THROW((void)jwt::decode<sample_claims>("..sig", secret), jwt::jwt_error);

  // Битый Base64URL в заголовке (невалидные символы '!' и '$')
  EXPECT_THROW((void)jwt::decode<sample_claims>("!!!invalid$$$.e30.sig", secret), jwt::jwt_error);

  // Валидный заголовок и подпись, но битый Base64URL в payload
  const std::string valid_hdr = b64::encode_url(R"({"alg":"HS512","typ":"JWT"})", false);
  const std::string bad_payload = "%%%bad_base64%%%";
  const std::string signing_input = std::format("{}.{}", valid_hdr, bad_payload);
  const std::string valid_sig = jwt::detail::compute_signature_b64url(jwt::algorithm::hs512, secret, signing_input);
  const std::string bad_payload_token = std::format("{}.{}", signing_input, valid_sig);

  EXPECT_THROW((void)jwt::decode<sample_claims>(bad_payload_token, secret), jwt::jwt_error);
}


TEST(jwt_test, validates_exp_nbf_and_leeway) {
  constexpr std::string_view secret = "time-secret";
  using namespace std::chrono;

  const auto fixed_now = system_clock::time_point{seconds{1'800'000'000}};
  const std::int64_t now_sec = 1'800'000'000;

  jwt::verify_options time_opts{};
  time_opts.leeway = seconds{30};
  time_opts.now = fixed_now;

  // 1. Токен истёк 100 секунд назад (больше leeway = 30s) -> token_expired_error
  const std::string expired_token = jwt::encode(
    sample_claims{.sub = "u1", .exp = now_sec - 100},
    secret
  );
  EXPECT_THROW(
    (void)jwt::decode<sample_claims>(expired_token, secret, time_opts),
    jwt::token_expired_error
  );

  // 2. Токен истёк 10 секунд назад, но укладывается в leeway = 30s -> успех
  const std::string within_leeway_token = jwt::encode(
    sample_claims{.sub = "u1", .exp = now_sec - 10},
    secret
  );
  EXPECT_NO_THROW(
    (void)jwt::decode<sample_claims>(within_leeway_token, secret, time_opts)
  );

  // 3. Токен ещё не начал действовать (nbf в будущем на 120s) -> token_expired_error
  const std::string future_token = jwt::encode(
    sample_claims{.sub = "u1", .nbf = now_sec + 120},
    secret
  );
  EXPECT_THROW(
    (void)jwt::decode<sample_claims>(future_token, secret, time_opts),
    jwt::token_expired_error
  );

  // 4. Отключение проверки времени (verify_time = false) пропускает просроченный токен
  jwt::verify_options no_time_opts{};
  no_time_opts.verify_time = false;
  EXPECT_NO_THROW(
    (void)jwt::decode<sample_claims>(expired_token, secret, no_time_opts)
  );
}


TEST(jwt_test, validates_issuer_and_audience) {
  constexpr std::string_view secret = "claims-secret";

  // Проверка iss и строкового aud
  const std::string token = jwt::encode(
    sample_claims{.sub = "svc", .iss = "identity-provider", .aud = "orders-service"},
    secret
  );

  jwt::verify_options valid_opts{};
  valid_opts.expected_issuer = "identity-provider";
  valid_opts.expected_audience = "orders-service";
  EXPECT_NO_THROW((void)jwt::decode<sample_claims>(token, secret, valid_opts));

  jwt::verify_options wrong_iss_opts{};
  wrong_iss_opts.expected_issuer = "other-issuer";
  EXPECT_THROW((void)jwt::decode<sample_claims>(token, secret, wrong_iss_opts), jwt::jwt_error);

  jwt::verify_options wrong_aud_opts{};
  wrong_aud_opts.expected_audience = "other-service";
  EXPECT_THROW((void)jwt::decode<sample_claims>(token, secret, wrong_aud_opts), jwt::jwt_error);

  // Проверка aud в виде массива строк ["billing", "analytics"]
  const std::string multi_aud_token = jwt::encode(
    multi_aud_claims{.sub = "svc", .aud = {"billing", "analytics"}},
    secret
  );

  jwt::verify_options multi_ok_opts{};
  multi_ok_opts.expected_audience = "analytics";
  const auto decoded_multi = jwt::decode<multi_aud_claims>(multi_aud_token, secret, multi_ok_opts);
  EXPECT_EQ(decoded_multi.sub, "svc");

  jwt::verify_options multi_bad_opts{};
  multi_bad_opts.expected_audience = "unknown";
  EXPECT_THROW((void)jwt::decode<multi_aud_claims>(multi_aud_token, secret, multi_bad_opts), jwt::jwt_error);
}
