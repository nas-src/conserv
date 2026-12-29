module conserv.jwt;

import std;
import conserv;
import conserv.codec;
import conserv.crypto;
import conserv.schema;


namespace conserv::jwt::detail {


std::string compute_signature_b64url(
  algorithm alg,
  std::string_view secret,
  std::string_view signing_input
) {
  if (alg == algorithm::hs512) {
    const auto mac = crypto::hmac::sha512(secret, signing_input);
    return codec::base64::encode_url(mac, false);
  }
  const auto mac = crypto::hmac::sha256(secret, signing_input);
  return codec::base64::encode_url(mac, false);
}


bool constant_time_equal(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }
  volatile std::uint8_t diff = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    diff = static_cast<std::uint8_t>(
      diff | (static_cast<std::uint8_t>(a[i]) ^ static_cast<std::uint8_t>(b[i]))
    );
  }
  return diff == 0;
}


void validate_header_and_signature(
  std::string_view token,
  std::string_view secret,
  const verify_options& opts,
  std::string& out_payload_json
) {
  if (opts.verify_signature && secret.empty()) {
    throw invalid_argument("jwt secret key cannot be empty when verify_signature is true");
  }

  const auto dot1 = token.find('.');
  if (dot1 == std::string_view::npos) {
    throw jwt_error("malformed JWT: missing first '.' separator");
  }

  const auto dot2 = token.find('.', dot1 + 1);
  if (dot2 == std::string_view::npos || token.find('.', dot2 + 1) != std::string_view::npos) {
    throw jwt_error("malformed JWT: expected exactly 3 dot-separated segments");
  }

  const std::string_view hdr_b64 = token.substr(0, dot1);
  const std::string_view payload_b64 = token.substr(dot1 + 1, dot2 - (dot1 + 1));
  const std::string_view sig_b64 = token.substr(dot2 + 1);
  const std::string_view signing_input = token.substr(0, dot2);

  if (hdr_b64.empty() || payload_b64.empty() || (opts.verify_signature && sig_b64.empty())) {
    throw jwt_error("malformed JWT: empty segment");
  }

  // 1. Декодируем и валидируем заголовок
  const auto hdr_bytes = codec::base64::decode_url(hdr_b64);
  if (!hdr_bytes) {
    throw jwt_error("malformed JWT header: invalid base64url encoding");
  }
  const std::string_view hdr_json(reinterpret_cast<const char*>(hdr_bytes->data()), hdr_bytes->size());

  jwt_header hdr;
  try {
    hdr = schema::json::decode<jwt_header>(hdr_json);
  } catch (const std::exception&) {
    throw jwt_error("malformed JWT header: invalid JSON");
  }

  // 2. Если включена проверка подписи — сверяем алгоритм и HMAC
  if (opts.verify_signature) {
    const std::string_view expected_alg_str = (opts.expected_alg == algorithm::hs512) ? "HS512" : "HS256";
    if (hdr.alg != expected_alg_str) {
      throw signature_error(std::format("JWT algorithm mismatch: expected {}, got {}", expected_alg_str, hdr.alg));
    }

    const std::string expected_sig = compute_signature_b64url(opts.expected_alg, secret, signing_input);
    if (!constant_time_equal(sig_b64, expected_sig)) {
      throw signature_error("JWT signature verification failed");
    }
  }

  // 3. Декодируем payload
  const auto payload_bytes = codec::base64::decode_url(payload_b64);
  if (!payload_bytes) {
    throw jwt_error("malformed JWT payload: invalid base64url encoding");
  }
  out_payload_json.assign(
    reinterpret_cast<const char*>(payload_bytes->data()),
    payload_bytes->size()
  );
}


void validate_registered_claims(std::string_view payload_json, const verify_options& opts) {
  if (!opts.verify_time && !opts.expected_issuer.has_value() && !opts.expected_audience.has_value()) {
    return;
  }

  schema::value doc;
  try {
    doc = schema::json::decode<schema::value>(payload_json);
  } catch (const std::exception&) {
    throw jwt_error("malformed JWT payload: invalid JSON");
  }

  if (!doc.is_object()) {
    throw jwt_error("malformed JWT payload: root must be a JSON object");
  }

  if (opts.verify_time) {
    const auto now_tp = opts.now.value_or(std::chrono::system_clock::now());
    const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
      now_tp.time_since_epoch()
    ).count();
    const auto leeway_sec = opts.leeway.count();

    if (doc.contains("exp") && !doc["exp"].is_null()) {
      if (!doc["exp"].is_number()) {
        throw jwt_error("invalid 'exp' claim type: expected numeric timestamp");
      }
      const auto exp_sec = doc["exp"].as<std::int64_t>();
      if (now_sec >= exp_sec + leeway_sec) {
        throw token_expired_error("JWT token has expired");
      }
    }

    if (doc.contains("nbf") && !doc["nbf"].is_null()) {
      if (!doc["nbf"].is_number()) {
        throw jwt_error("invalid 'nbf' claim type: expected numeric timestamp");
      }
      const auto nbf_sec = doc["nbf"].as<std::int64_t>();
      if (now_sec + leeway_sec < nbf_sec) {
        throw token_expired_error("JWT token is not valid yet (nbf)");
      }
    }
  }

  if (opts.expected_issuer.has_value()) {
    if (!doc.contains("iss") || !doc["iss"].is_string() ||
        doc["iss"].as<std::string_view>() != *opts.expected_issuer) {
      throw jwt_error("JWT 'iss' (issuer) claim mismatch");
    }
  }

  if (opts.expected_audience.has_value()) {
    bool aud_matched = false;
    if (doc.contains("aud")) {
      const auto& aud = doc["aud"];
      if (aud.is_string()) {
        aud_matched = (aud.as<std::string_view>() == *opts.expected_audience);
      } else if (aud.is_array()) {
        for (std::size_t i = 0; i < aud.size(); ++i) {
          if (aud[i].is_string() && aud[i].as<std::string_view>() == *opts.expected_audience) {
            aud_matched = true;
            break;
          }
        }
      }
    }
    if (!aud_matched) {
      throw jwt_error("JWT 'aud' (audience) claim mismatch");
    }
  }
}


} // namespace conserv::jwt::detail
