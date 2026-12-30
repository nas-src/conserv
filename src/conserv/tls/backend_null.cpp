module conserv.tls;

import std;
import conserv;
import :config;
import :error;
import :backend;


namespace conserv::tls::detail {
namespace {


[[noreturn]] void throw_backend_unavailable() {
  throw backend_unavailable_error(
    "TLS backend is not enabled; configure conserv with -DCONSERV_WITH_TLS=ON"
  );
}


} // namespace


std::shared_ptr<const backend_context> create_client_backend(const client_config&) {
  throw_backend_unavailable();
}


std::shared_ptr<const backend_context> create_server_backend(const server_config&) {
  throw_backend_unavailable();
}


} // namespace conserv::tls::detail
