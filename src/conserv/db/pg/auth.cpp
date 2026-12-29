module conserv.db.pg;

import std;
import conserv;
import conserv.db;
import conserv.codec;
import conserv.crypto;
import :auth;


namespace conserv::db::pg::detail {
namespace {


void fill_random_bytes(std::span<std::uint8_t> out) {
  std::random_device rd;
  std::size_t i = 0;
  while (i < out.size()) {
    const unsigned int val = rd();
    const std::size_t chunk = std::min(sizeof(val), out.size() - i);
    std::memcpy(out.data() + i, &val, chunk);
    i += chunk;
  }
}


std::string_view find_scram_attr(std::string_view msg, char key) {
  std::size_t pos = 0;
  while (pos < msg.size()) {
    const auto comma = msg.find(',', pos);
    const std::string_view part = (comma == std::string_view::npos)
      ? msg.substr(pos)
      : msg.substr(pos, comma - pos);

    if (part.size() >= 2 && part[0] == key && part[1] == '=') {
      return part.substr(2);
    }

    if (comma == std::string_view::npos) {
      break;
    }
    pos = comma + 1;
  }
  return {};
}


} // namespace


scram_client::scram_client(std::string password)
  : password_(std::move(password)) {
  std::array<std::uint8_t, 18> nonce_bytes{};
  fill_random_bytes(nonce_bytes);
  client_nonce_ = codec::base64::encode(nonce_bytes);
}


std::string scram_client::client_first_message() {
  // RFC 7677 / PostgreSQL: имя пользователя уже передано в StartupMessage, поэтому n= пустое
  client_first_bare_ = std::format("n=,r={}", client_nonce_);
  return std::format("n,,{}", client_first_bare_);
}


std::string scram_client::process_server_first(std::string_view server_first) {
  const std::string_view combined_nonce = find_scram_attr(server_first, 'r');
  const std::string_view salt_b64 = find_scram_attr(server_first, 's');
  const std::string_view iter_str = find_scram_attr(server_first, 'i');

  if (combined_nonce.empty() || salt_b64.empty() || iter_str.empty()) {
    throw db::database_error("malformed SCRAM server-first-message from PostgreSQL");
  }

  if (!combined_nonce.starts_with(client_nonce_) || combined_nonce.size() <= client_nonce_.size()) {
    throw db::database_error("invalid server nonce in SCRAM-SHA-256 authentication");
  }

  std::uint32_t iterations = 0;
  auto [ptr, ec] = std::from_chars(iter_str.data(), iter_str.data() + iter_str.size(), iterations);
  if (ec != std::errc{} || ptr != iter_str.data() + iter_str.size() || iterations == 0) {
    throw db::database_error("invalid iteration count in SCRAM-SHA-256 authentication");
  }

  const auto salt = codec::base64::decode(salt_b64);
  if (!salt.has_value()) {
    throw db::database_error("invalid base64 salt in SCRAM-SHA-256 server-first-message");
  }

  const auto salted_password = crypto::pbkdf2::sha256(password_, *salt, iterations);

  constexpr std::string_view client_key_label = "Client Key";
  constexpr std::string_view server_key_label = "Server Key";

  const auto client_key = crypto::hmac::sha256(
    salted_password,
    std::as_bytes(std::span{client_key_label})
  );
  const auto stored_key = crypto::sha256::compute(std::as_bytes(std::span{client_key}));

  const std::string client_final_without_proof = std::format("c=biws,r={}", combined_nonce);
  const std::string auth_message = std::format(
    "{},{},{}",
    client_first_bare_,
    server_first,
    client_final_without_proof
  );

  const auto client_signature = crypto::hmac::sha256(
    std::as_bytes(std::span{stored_key}),
    std::as_bytes(std::span{auth_message})
  );

  crypto::sha256::digest client_proof{};
  for (std::size_t i = 0; i < client_proof.size(); ++i) {
    client_proof[i] = client_key[i] ^ client_signature[i];
  }

  const auto server_key = crypto::hmac::sha256(
    salted_password,
    std::as_bytes(std::span{server_key_label})
  );
  server_signature_ = crypto::hmac::sha256(
    std::as_bytes(std::span{server_key}),
    std::as_bytes(std::span{auth_message})
  );

  const std::string proof_b64 = codec::base64::encode(client_proof);
  return std::format("{},p={}", client_final_without_proof, proof_b64);
}


void scram_client::verify_server_final(std::string_view server_final) const {
  const std::string_view err = find_scram_attr(server_final, 'e');
  if (!err.empty()) {
    throw db::database_error(std::format("SCRAM-SHA-256 authentication failed: {}", err));
  }

  const std::string_view verifier_b64 = find_scram_attr(server_final, 'v');
  if (verifier_b64.empty()) {
    throw db::database_error("missing server signature verifier in SCRAM-SHA-256 server-final-message");
  }

  const auto decoded = codec::base64::decode(verifier_b64);
  if (!decoded.has_value() ||
      !std::ranges::equal(*decoded, std::as_bytes(std::span{server_signature_}))) {
    throw db::database_error("SCRAM-SHA-256 server signature verification failed");
  }
}


} // namespace conserv::db::pg::detail
