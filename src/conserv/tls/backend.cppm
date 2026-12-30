module conserv.tls:backend;

import std;
import conserv;
import conserv.io;
import :config;


namespace conserv::tls::detail {


enum class backend_io_status {
  ok,
  want_read,
  want_write,
  closed,
};


struct backend_io_result {
  backend_io_status status = backend_io_status::ok;
  std::size_t        bytes = 0;
};


class backend_session {
public:
  virtual ~backend_session() = default;

  virtual void configure_client(const client_options& options) = 0;
  virtual backend_io_result handshake() = 0;
  virtual backend_io_result read(std::span<std::byte> buffer) = 0;
  virtual backend_io_result write(std::span<const std::byte> buffer) = 0;
  virtual backend_io_result shutdown() = 0;

  virtual bool has_outbound() const noexcept = 0;
  virtual std::size_t drain_outbound(std::span<std::byte> buffer) = 0;
  virtual void feed_inbound(std::span<const std::byte> data) = 0;

  virtual std::optional<std::string_view> alpn_protocol() const noexcept = 0;
  virtual tls_version negotiated_version() const = 0;
};


class backend_context {
public:
  virtual ~backend_context() = default;
  virtual std::unique_ptr<backend_session> create_session() const = 0;
};


class context_impl {
public:
  explicit context_impl(std::shared_ptr<const backend_context> backend_context) noexcept
    : backend(std::move(backend_context)) {
  }

  std::shared_ptr<const backend_context> backend;
};


std::shared_ptr<const backend_context> create_client_backend(const client_config& config);
std::shared_ptr<const backend_context> create_server_backend(const server_config& config);


class ssl_session_impl {
public:
  enum class state {
    active,
    shutdown_done,
    failed,
  };

  ssl_session_impl(
    io::rw_stream& inner,
    std::shared_ptr<const backend_context> context,
    std::unique_ptr<backend_session> session
  ) noexcept
    : inner_(&inner)
    , context_(std::move(context))
    , session_(std::move(session)) {
  }

  ssl_session_impl(const ssl_session_impl&) = delete;
  ssl_session_impl& operator=(const ssl_session_impl&) = delete;

  awaitable<void> handshake_client(client_options options);
  awaitable<void> handshake_server();

  awaitable<std::size_t> read(std::span<std::byte> buffer);
  awaitable<std::size_t> write(std::span<const std::byte> buffer);
  awaitable<void> flush();
  awaitable<void> shutdown();

  std::optional<std::string_view> alpn_protocol() const noexcept;
  tls_version negotiated_version() const;

private:
  awaitable<void> run_handshake();
  awaitable<void> flush_outbound();
  awaitable<bool> fill_inbound(std::span<std::byte> buffer);
  void check_active() const;
  void mark_failed() noexcept;

  io::rw_stream*                         inner_;
  std::shared_ptr<const backend_context> context_;
  std::unique_ptr<backend_session>       session_;
  conserv::mutex                         ssl_mutex_;
  conserv::mutex                         inbound_mutex_;
  conserv::mutex                         outbound_mutex_;
  std::atomic<state>                     state_{state::active};
  std::optional<std::string>             alpn_protocol_;
  tls_version                            negotiated_version_ = tls_version::tls_1_2;
};


} // namespace conserv::tls::detail
