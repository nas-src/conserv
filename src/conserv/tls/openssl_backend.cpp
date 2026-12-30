module;

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/tls1.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

module conserv.tls;

import std;
import conserv;
import :config;
import :error;
import :backend;


namespace conserv::tls::detail {
namespace {


struct bio_deleter {
  void operator()(BIO* bio) const noexcept {
    if (bio != nullptr) {
      BIO_free(bio);
    }
  }
};
using bio_ptr = std::unique_ptr<BIO, bio_deleter>;


struct x509_deleter {
  void operator()(X509* cert) const noexcept {
    if (cert != nullptr) {
      X509_free(cert);
    }
  }
};
using x509_ptr = std::unique_ptr<X509, x509_deleter>;


struct pkey_deleter {
  void operator()(EVP_PKEY* key) const noexcept {
    if (key != nullptr) {
      EVP_PKEY_free(key);
    }
  }
};
using pkey_ptr = std::unique_ptr<EVP_PKEY, pkey_deleter>;


struct ssl_ctx_deleter {
  void operator()(SSL_CTX* ctx) const noexcept {
    if (ctx != nullptr) {
      SSL_CTX_free(ctx);
    }
  }
};
using ssl_ctx_ptr = std::unique_ptr<SSL_CTX, ssl_ctx_deleter>;


struct ssl_deleter {
  void operator()(SSL* ssl) const noexcept {
    if (ssl != nullptr) {
      SSL_free(ssl);
    }
  }
};
using ssl_ptr = std::unique_ptr<SSL, ssl_deleter>;


struct x509_info_stack_deleter {
  void operator()(STACK_OF(X509_INFO)* stack) const noexcept {
    if (stack != nullptr) {
      sk_X509_INFO_pop_free(stack, X509_INFO_free);
    }
  }
};
using x509_info_stack_ptr = std::unique_ptr<STACK_OF(X509_INFO), x509_info_stack_deleter>;


std::string collect_openssl_errors() {
  std::string result;
  unsigned long code = 0;
  while ((code = ERR_get_error()) != 0) {
    char text[256];
    ERR_error_string_n(code, text, sizeof(text));
    if (!result.empty()) {
      result += "; ";
    }
    result += text;
  }
  return result;
}


[[noreturn]] void throw_typed_error(error_kind kind, std::string_view what) {
  switch (kind) {
  case error_kind::protocol:
    throw error(error_kind::protocol, what);
  case error_kind::certificate:
    throw certificate_error(what);
  case error_kind::hostname_mismatch:
    throw hostname_mismatch_error(what);
  case error_kind::unexpected_eof:
    throw unexpected_eof_error(what);
  case error_kind::configuration:
    throw configuration_error(what);
  case error_kind::backend_unavailable:
    throw backend_unavailable_error(what);
  }
  throw error(error_kind::protocol, what);
}


[[noreturn]] void throw_openssl_error(error_kind kind, std::string_view context) {
  std::string details = collect_openssl_errors();
  if (details.empty()) {
    details = "unknown OpenSSL error";
  }
  throw_typed_error(kind, std::format("{}: {}", context, details));
}


[[noreturn]] void throw_ssl_error(std::string_view context, SSL* ssl) {
  std::string details = collect_openssl_errors();
  error_kind kind = error_kind::protocol;

  if (ssl != nullptr) {
    const long verify_result = SSL_get_verify_result(ssl);
    if (verify_result != X509_V_OK) {
      if (verify_result == X509_V_ERR_HOSTNAME_MISMATCH ||
          verify_result == X509_V_ERR_IP_ADDRESS_MISMATCH) {
        kind = error_kind::hostname_mismatch;
      } else {
        kind = error_kind::certificate;
      }
      if (!details.empty()) {
        details += "; ";
      }
      details += "certificate verify failed: ";
      details += X509_verify_cert_error_string(verify_result);
    }
  }

  if (kind == error_kind::protocol) {
    if (details.find("certificate") != std::string::npos ||
        details.find("Certificate") != std::string::npos) {
      kind = error_kind::certificate;
    }
  }

  if (details.empty()) {
    details = "unknown OpenSSL error";
  }
  throw_typed_error(kind, std::format("{}: {}", context, details));
}


bio_ptr make_mem_bio(std::string_view pem, std::string_view context) {
  if (pem.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    throw configuration_error(std::format("{}: PEM data is too large", context));
  }

  ERR_clear_error();
  BIO* raw = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
  if (raw == nullptr) {
    throw_openssl_error(error_kind::configuration, context);
  }
  return bio_ptr(raw);
}


int read_password_callback(char* buffer, int size, int /*rwflag*/, void* userdata) {
  if (buffer == nullptr || size <= 0 || userdata == nullptr) {
    return 0;
  }

  const auto& password = *static_cast<const std::string*>(userdata);
  const std::size_t max_len = static_cast<std::size_t>(size);
  const std::size_t len = std::min(password.size(), max_len);
  if (len > 0) {
    std::memcpy(buffer, password.data(), len);
  }
  return static_cast<int>(len);
}


void load_identity(
  SSL_CTX* ctx,
  const std::string& certificate_chain_pem,
  const std::string& private_key_pem,
  const std::string& private_key_password,
  std::string_view role
) {
  auto cert_bio = make_mem_bio(certificate_chain_pem, "failed to load certificate chain");

  ERR_clear_error();
  x509_ptr leaf(PEM_read_bio_X509_AUX(cert_bio.get(), nullptr, nullptr, nullptr));
  if (!leaf) {
    throw_openssl_error(
      error_kind::configuration,
      std::format("failed to parse {} certificate chain PEM", role)
    );
  }

  if (SSL_CTX_use_certificate(ctx, leaf.get()) != 1) {
    throw_openssl_error(
      error_kind::configuration,
      std::format("failed to set {} certificate", role)
    );
  }

  while (true) {
    ERR_clear_error();
    X509* raw_extra = PEM_read_bio_X509(cert_bio.get(), nullptr, nullptr, nullptr);
    if (raw_extra == nullptr) {
      ERR_clear_error();
      break;
    }

    x509_ptr extra(raw_extra);
    if (SSL_CTX_add_extra_chain_cert(ctx, extra.get()) != 1) {
      throw_openssl_error(
        error_kind::configuration,
        std::format("failed to add {} certificate chain entry", role)
      );
    }
    // SSL_CTX_add_extra_chain_cert() забирает владение сертификатом.
    static_cast<void>(extra.release());
  }

  auto key_bio = make_mem_bio(private_key_pem, "failed to load private key");

  ERR_clear_error();
  void* password_arg = const_cast<std::string*>(&private_key_password);
  pkey_ptr key(PEM_read_bio_PrivateKey(
    key_bio.get(),
    nullptr,
    &read_password_callback,
    password_arg
  ));
  if (!key) {
    throw_openssl_error(
      error_kind::configuration,
      std::format("failed to parse {} private key PEM", role)
    );
  }

  if (SSL_CTX_use_PrivateKey(ctx, key.get()) != 1) {
    throw_openssl_error(
      error_kind::configuration,
      std::format("failed to set {} private key", role)
    );
  }

  if (SSL_CTX_check_private_key(ctx) != 1) {
    throw_openssl_error(
      error_kind::configuration,
      std::format("{} private key does not match certificate", role)
    );
  }
}


void load_ca_bundle(SSL_CTX* ctx, std::string_view ca_bundle_pem) {
  auto bio = make_mem_bio(ca_bundle_pem, "failed to load CA bundle");

  ERR_clear_error();
  x509_info_stack_ptr infos(PEM_X509_INFO_read_bio(
    bio.get(),
    nullptr,
    nullptr,
    nullptr
  ));
  if (!infos) {
    throw_openssl_error(error_kind::configuration, "failed to parse CA bundle PEM");
  }

  X509_STORE* store = SSL_CTX_get_cert_store(ctx);
  if (store == nullptr) {
    throw_openssl_error(error_kind::configuration, "SSL_CTX_get_cert_store failed");
  }

  const int count = sk_X509_INFO_num(infos.get());
  for (int index = 0; index < count; ++index) {
    X509_INFO* info = sk_X509_INFO_value(infos.get(), index);
    if (info == nullptr || info->x509 == nullptr) {
      continue;
    }

    ERR_clear_error();
    if (X509_STORE_add_cert(store, info->x509) != 1) {
      const unsigned long code = ERR_peek_last_error();
      if (ERR_GET_REASON(code) == X509_R_CERT_ALREADY_IN_HASH_TABLE) {
        ERR_clear_error();
        continue;
      }
      throw_openssl_error(error_kind::configuration, "X509_STORE_add_cert failed");
    }
  }
}


std::vector<unsigned char> build_alpn_wire(const std::vector<std::string>& protocols) {
  std::vector<unsigned char> wire;
  for (const auto& protocol : protocols) {
    wire.push_back(static_cast<unsigned char>(protocol.size()));
    for (const char symbol : protocol) {
      wire.push_back(static_cast<unsigned char>(symbol));
    }
  }
  return wire;
}


bool is_ip_literal(const std::string& value) {
  ::in_addr ipv4{};
  ::in6_addr ipv6{};
  return ::inet_pton(AF_INET, value.c_str(), &ipv4) == 1 ||
         ::inet_pton(AF_INET6, value.c_str(), &ipv6) == 1;
}


int to_openssl_version(tls_version version) noexcept {
  return version == tls_version::tls_1_3 ? TLS1_3_VERSION : TLS1_2_VERSION;
}


tls_version from_openssl_version(int version) {
  if (version == TLS1_3_VERSION) {
    return tls_version::tls_1_3;
  }
  if (version == TLS1_2_VERSION) {
    return tls_version::tls_1_2;
  }
  throw error(error_kind::protocol, "TLS negotiated an unsupported protocol version");
}


class openssl_session final : public backend_session {
public:
  openssl_session(SSL_CTX* ctx, bool server)
    : server_(server) {
    ERR_clear_error();
    SSL* raw_ssl = SSL_new(ctx);
    if (raw_ssl == nullptr) {
      throw_openssl_error(error_kind::protocol, "SSL_new failed");
    }
    ssl_.reset(raw_ssl);

    bio_ptr rbio(BIO_new(BIO_s_mem()));
    bio_ptr wbio(BIO_new(BIO_s_mem()));
    if (!rbio || !wbio) {
      throw_openssl_error(error_kind::protocol, "failed to allocate memory BIO");
    }

    // Пустой read-BIO должен означать WANT_READ, а не EOF.
    static_cast<void>(BIO_set_mem_eof_return(rbio.get(), -1));

    rbio_ = rbio.get();
    wbio_ = wbio.get();
    SSL_set_bio(ssl_.get(), rbio.release(), wbio.release());

    if (server_) {
      SSL_set_accept_state(ssl_.get());
    } else {
      SSL_set_connect_state(ssl_.get());
    }
  }

  openssl_session(const openssl_session&) = delete;
  openssl_session& operator=(const openssl_session&) = delete;

  void configure_client(const client_options& options) override {
    if (server_) {
      throw logic_error("configure_client() called on a server TLS session");
    }
    if (options.server_name.empty()) {
      if (options.verify_hostname) {
        throw invalid_argument(
          "TLS server_name cannot be empty when verify_hostname is enabled"
        );
      }
      return;
    }

    const bool ip = is_ip_literal(options.server_name);

    if (!ip) {
      ERR_clear_error();
      if (SSL_set_tlsext_host_name(ssl_.get(), options.server_name.c_str()) != 1) {
        throw_ssl_error("failed to set SNI", ssl_.get());
      }
    }

    if ((SSL_get_verify_mode(ssl_.get()) & SSL_VERIFY_PEER) != 0 &&
        options.verify_hostname) {
      X509_VERIFY_PARAM* param = SSL_get0_param(ssl_.get());
      if (param == nullptr) {
        throw error(error_kind::protocol, "SSL_get0_param() returned null");
      }

      X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
      const int result = ip
        ? X509_VERIFY_PARAM_set1_ip_asc(param, options.server_name.c_str())
        : X509_VERIFY_PARAM_set1_host(
            param,
            options.server_name.data(),
            options.server_name.size()
          );
      if (result != 1) {
        throw_ssl_error("failed to configure hostname verification", ssl_.get());
      }
    }
  }

  backend_io_result handshake() override {
    ERR_clear_error();
    const int result = SSL_do_handshake(ssl_.get());
    if (result == 1) {
      return {backend_io_status::ok, 0};
    }

    const int error = SSL_get_error(ssl_.get(), result);
    switch (error) {
    case SSL_ERROR_WANT_READ:
      return {backend_io_status::want_read, 0};
    case SSL_ERROR_WANT_WRITE:
      return {backend_io_status::want_write, 0};
    case SSL_ERROR_ZERO_RETURN:
      return {backend_io_status::closed, 0};
    case SSL_ERROR_SYSCALL:
      throw unexpected_eof_error("TLS handshake: unexpected transport EOF");
    default:
      throw_ssl_error("TLS handshake failed", ssl_.get());
    }
  }

  backend_io_result read(std::span<std::byte> buffer) override {
    if (buffer.empty()) {
      return {backend_io_status::ok, 0};
    }

    const std::size_t max_chunk = static_cast<std::size_t>(std::numeric_limits<int>::max());
    const std::size_t length = std::min(buffer.size(), max_chunk);

    ERR_clear_error();
    const int result = SSL_read(
      ssl_.get(),
      buffer.data(),
      static_cast<int>(length)
    );

    if (result > 0) {
      return {backend_io_status::ok, static_cast<std::size_t>(result)};
    }

    const int error = SSL_get_error(ssl_.get(), result);
    switch (error) {
    case SSL_ERROR_WANT_READ:
      return {backend_io_status::want_read, 0};
    case SSL_ERROR_WANT_WRITE:
      return {backend_io_status::want_write, 0};
    case SSL_ERROR_ZERO_RETURN:
      return {backend_io_status::closed, 0};
    case SSL_ERROR_SYSCALL:
      throw unexpected_eof_error("TLS read: unexpected transport EOF");
    default:
      throw_ssl_error("TLS read failed", ssl_.get());
    }
  }

  backend_io_result write(std::span<const std::byte> buffer) override {
    if (buffer.empty()) {
      return {backend_io_status::ok, 0};
    }

    const std::size_t max_chunk = static_cast<std::size_t>(std::numeric_limits<int>::max());
    const std::size_t length = std::min(buffer.size(), max_chunk);

    ERR_clear_error();
    const int result = SSL_write(
      ssl_.get(),
      buffer.data(),
      static_cast<int>(length)
    );

    if (result > 0) {
      return {backend_io_status::ok, static_cast<std::size_t>(result)};
    }

    const int error = SSL_get_error(ssl_.get(), result);
    switch (error) {
    case SSL_ERROR_WANT_READ:
      return {backend_io_status::want_read, 0};
    case SSL_ERROR_WANT_WRITE:
      return {backend_io_status::want_write, 0};
    case SSL_ERROR_ZERO_RETURN:
      return {backend_io_status::closed, 0};
    case SSL_ERROR_SYSCALL:
      throw unexpected_eof_error("TLS write: unexpected transport EOF");
    default:
      throw_ssl_error("TLS write failed", ssl_.get());
    }
  }

  backend_io_result shutdown() override {
    ERR_clear_error();
    const int result = SSL_shutdown(ssl_.get());
    if (result >= 0) {
      // 0 — наш close_notify сформирован и ждёт отправки в wbio; 1 — завершено.
      return {backend_io_status::ok, 0};
    }

    const int error = SSL_get_error(ssl_.get(), result);
    switch (error) {
    case SSL_ERROR_WANT_READ:
      return {backend_io_status::want_read, 0};
    case SSL_ERROR_WANT_WRITE:
      return {backend_io_status::want_write, 0};
    case SSL_ERROR_ZERO_RETURN:
      return {backend_io_status::closed, 0};
    default:
      throw_ssl_error("TLS shutdown failed", ssl_.get());
    }
  }

  bool has_outbound() const noexcept override {
    return wbio_ != nullptr && BIO_ctrl_pending(wbio_) > 0;
  }

  std::size_t drain_outbound(std::span<std::byte> buffer) override {
    if (wbio_ == nullptr || buffer.empty()) {
      return 0;
    }

    const std::size_t max_chunk = static_cast<std::size_t>(std::numeric_limits<int>::max());
    const std::size_t length = std::min(buffer.size(), max_chunk);

    const int result = BIO_read(wbio_, buffer.data(), static_cast<int>(length));
    if (result <= 0) {
      return 0;
    }
    return static_cast<std::size_t>(result);
  }

  void feed_inbound(std::span<const std::byte> data) override {
    if (rbio_ == nullptr || data.empty()) {
      return;
    }

    const std::size_t max_chunk = static_cast<std::size_t>(std::numeric_limits<int>::max());
    std::size_t offset = 0;
    while (offset < data.size()) {
      const std::size_t chunk = std::min(data.size() - offset, max_chunk);
      const int written = BIO_write(
        rbio_,
        data.data() + offset,
        static_cast<int>(chunk)
      );
      if (written <= 0) {
        throw_openssl_error(
          error_kind::protocol,
          "failed to feed TLS inbound buffer"
        );
      }
      offset += static_cast<std::size_t>(written);
    }
  }

  std::optional<std::string_view> alpn_protocol() const noexcept override {
    const unsigned char* data = nullptr;
    unsigned int length = 0;
    SSL_get0_alpn_selected(ssl_.get(), &data, &length);
    if (data == nullptr || length == 0) {
      return std::nullopt;
    }
    return std::string_view(
      reinterpret_cast<const char*>(data),
      static_cast<std::size_t>(length)
    );
  }

  tls_version negotiated_version() const override {
    return from_openssl_version(SSL_version(ssl_.get()));
  }

private:
  ssl_ptr ssl_;
  BIO*    rbio_ = nullptr;
  BIO*    wbio_ = nullptr;
  bool    server_ = false;
};


class openssl_context final : public backend_context {
public:
  explicit openssl_context(const client_config& config) {
    initialize(false, config.min_version, config.max_version, config.alpn_protocols);

    SSL_CTX_set_verify(
      ctx_.get(),
      config.verify == verify_mode::none ? SSL_VERIFY_NONE : SSL_VERIFY_PEER,
      nullptr
    );

    load_trust_store(config.ca_bundle_pem, config.use_system_ca);

    if (!config.certificate_chain_pem.empty()) {
      load_identity(
        ctx_.get(),
        config.certificate_chain_pem,
        config.private_key_pem,
        config.private_key_password,
        "client"
      );
    }
  }

  explicit openssl_context(const server_config& config) {
    initialize(true, config.min_version, config.max_version, config.alpn_protocols);

    int verify_flags = SSL_VERIFY_NONE;
    switch (config.client_verify) {
    case verify_mode::none:
      verify_flags = SSL_VERIFY_NONE;
      break;
    case verify_mode::peer:
      verify_flags = SSL_VERIFY_PEER;
      break;
    case verify_mode::require_peer:
      verify_flags = SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT;
      break;
    }
    SSL_CTX_set_verify(ctx_.get(), verify_flags, nullptr);

    load_trust_store(config.ca_bundle_pem, config.use_system_ca);

    load_identity(
      ctx_.get(),
      config.certificate_chain_pem,
      config.private_key_pem,
      config.private_key_password,
      "server"
    );
  }

  openssl_context(const openssl_context&) = delete;
  openssl_context& operator=(const openssl_context&) = delete;

  std::unique_ptr<backend_session> create_session() const override {
    return std::make_unique<openssl_session>(ctx_.get(), server_);
  }

private:
  void initialize(
    bool server,
    tls_version min_version,
    tls_version max_version,
    const std::vector<std::string>& alpn_protocols
  ) {
    server_ = server;

    ERR_clear_error();
    const SSL_METHOD* method = server ? TLS_server_method() : TLS_client_method();
    SSL_CTX* raw = SSL_CTX_new(method);
    if (raw == nullptr) {
      throw_openssl_error(error_kind::configuration, "SSL_CTX_new failed");
    }
    ctx_.reset(raw);

    ERR_clear_error();
    if (SSL_CTX_set_min_proto_version(raw, to_openssl_version(min_version)) != 1) {
      throw_openssl_error(
        error_kind::configuration,
        "failed to set minimum TLS protocol version"
      );
    }
    if (SSL_CTX_set_max_proto_version(raw, to_openssl_version(max_version)) != 1) {
      throw_openssl_error(
        error_kind::configuration,
        "failed to set maximum TLS protocol version"
      );
    }

    std::uint64_t options = 0;
#ifdef SSL_OP_NO_COMPRESSION
    options |= SSL_OP_NO_COMPRESSION;
#endif
#ifdef SSL_OP_NO_RENEGOTIATION
    options |= SSL_OP_NO_RENEGOTIATION;
#endif
#ifdef SSL_OP_CIPHER_SERVER_PREFERENCE
    if (server) {
      options |= SSL_OP_CIPHER_SERVER_PREFERENCE;
    }
#endif
    static_cast<void>(SSL_CTX_set_options(raw, options));

    if (!alpn_protocols.empty()) {
      alpn_wire_ = build_alpn_wire(alpn_protocols);
      if (server) {
        SSL_CTX_set_alpn_select_cb(raw, &openssl_context::alpn_select_callback, this);
      } else {
        if (SSL_CTX_set_alpn_protos(
              raw,
              alpn_wire_.data(),
              static_cast<unsigned int>(alpn_wire_.size())
            ) != 0) {
          throw_openssl_error(
            error_kind::configuration,
            "SSL_CTX_set_alpn_protos failed"
          );
        }
      }
    }
  }

  void load_trust_store(const std::string& ca_bundle_pem, bool use_system_ca) {
    if (use_system_ca) {
      ERR_clear_error();
      if (SSL_CTX_set_default_verify_paths(ctx_.get()) != 1) {
        if (ca_bundle_pem.empty()) {
          throw_openssl_error(
            error_kind::configuration,
            "failed to load system CA store"
          );
        }
        ERR_clear_error();
      }
    }

    if (!ca_bundle_pem.empty()) {
      load_ca_bundle(ctx_.get(), ca_bundle_pem);
    }
  }

  static int alpn_select_callback(
    SSL* /*ssl*/,
    const unsigned char** out,
    unsigned char* outlen,
    const unsigned char* in,
    unsigned int inlen,
    void* arg
  ) {
    auto* self = static_cast<openssl_context*>(arg);
    if (self == nullptr || self->alpn_wire_.empty()) {
      return SSL_TLSEXT_ERR_NOACK;
    }

    unsigned char* selected = nullptr;
    unsigned char selected_len = 0;
    const int result = SSL_select_next_proto(
      &selected,
      &selected_len,
      self->alpn_wire_.data(),
      static_cast<unsigned int>(self->alpn_wire_.size()),
      in,
      inlen
    );
    if (result != OPENSSL_NPN_NEGOTIATED) {
      return SSL_TLSEXT_ERR_NOACK;
    }

    *out = selected;
    *outlen = selected_len;
    return SSL_TLSEXT_ERR_OK;
  }

private:
  ssl_ctx_ptr              ctx_;
  std::vector<unsigned char> alpn_wire_;
  bool                     server_ = false;
};


} // namespace


std::shared_ptr<const backend_context> create_client_backend(const client_config& config) {
  return std::make_shared<openssl_context>(config);
}


std::shared_ptr<const backend_context> create_server_backend(const server_config& config) {
  return std::make_shared<openssl_context>(config);
}


} // namespace conserv::tls::detail
