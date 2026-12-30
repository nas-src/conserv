module conserv.tls;

import std;
import conserv;
import :config;
import :context;
import :error;
import :backend;


namespace conserv::tls {
namespace {


void validate_version_range(tls_version min_version, tls_version max_version) {
  if (static_cast<int>(min_version) > static_cast<int>(max_version)) {
    throw invalid_argument("TLS min_version cannot be greater than max_version");
  }
}


void validate_alpn(const std::vector<std::string>& protocols) {
  std::size_t total = 0;
  for (const auto& protocol : protocols) {
    if (protocol.empty() || protocol.size() > 255) {
      throw invalid_argument("ALPN protocol name must be 1..255 bytes long");
    }
    total += 1 + protocol.size();
  }
  if (total > std::numeric_limits<std::uint16_t>::max()) {
    throw invalid_argument("ALPN protocol list is too large");
  }
}


std::shared_ptr<const detail::backend_context> require_backend(
  std::shared_ptr<const detail::backend_context> backend
) {
  if (!backend) {
    throw backend_unavailable_error("TLS backend returned an empty context");
  }
  return backend;
}


} // namespace


client_context::client_context(client_config config) {
  validate_version_range(config.min_version, config.max_version);
  validate_alpn(config.alpn_protocols);
  if (config.certificate_chain_pem.empty() != config.private_key_pem.empty()) {
    throw invalid_argument(
      "client certificate_chain_pem and private_key_pem must be provided together"
    );
  }

  impl_ = std::make_shared<detail::context_impl>(
    require_backend(detail::create_client_backend(config))
  );
}


client_context::client_context(const client_context&) noexcept = default;
client_context& client_context::operator=(const client_context&) noexcept = default;
client_context::client_context(client_context&&) noexcept = default;
client_context& client_context::operator=(client_context&&) noexcept = default;
client_context::~client_context() = default;


server_context::server_context(server_config config) {
  validate_version_range(config.min_version, config.max_version);
  validate_alpn(config.alpn_protocols);
  if (config.certificate_chain_pem.empty() || config.private_key_pem.empty()) {
    throw invalid_argument("server certificate_chain_pem and private_key_pem are required");
  }

  impl_ = std::make_shared<detail::context_impl>(
    require_backend(detail::create_server_backend(config))
  );
}


server_context::server_context(const server_context&) noexcept = default;
server_context& server_context::operator=(const server_context&) noexcept = default;
server_context::server_context(server_context&&) noexcept = default;
server_context& server_context::operator=(server_context&&) noexcept = default;
server_context::~server_context() = default;


} // namespace conserv::tls
