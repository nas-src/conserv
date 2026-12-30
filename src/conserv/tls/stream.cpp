module conserv.tls;

import std;
import conserv;
import conserv.io;
import :config;
import :context;
import :error;
import :stream;
import :backend;


namespace conserv::tls {
namespace detail {


awaitable<void> ssl_session_impl::handshake_client(client_options options) {
  try {
    session_->configure_client(options);
  } catch (...) {
    mark_failed();
    throw;
  }
  co_await run_handshake();
}


awaitable<void> ssl_session_impl::handshake_server() {
  co_await run_handshake();
}


awaitable<void> ssl_session_impl::run_handshake() {
  std::array<std::byte, 16 * 1024> inbound;
  std::exception_ptr failure;
  bool flush_alert = false;

  try {
    while (true) {
      backend_io_result result;
      {
        auto lock = co_await ssl_mutex_.lock_scoped();
        result = session_->handshake();
      }

      if (result.status == backend_io_status::ok) {
        break;
      }
      if (result.status == backend_io_status::closed) {
        throw error(
          error_kind::protocol,
          "TLS peer closed connection during handshake"
        );
      }
      if (result.status == backend_io_status::want_write) {
        co_await flush_outbound();
        continue;
      }

      // want_read: сначала отправляем всё, что backend уже сформировал
      // (например, ServerHello/Finished), и только затем ждём байты от пира.
      co_await flush_outbound();
      if (!co_await fill_inbound(inbound)) {
        throw unexpected_eof_error("unexpected EOF during TLS handshake");
      }
    }

    // Финальный flight handshake (Finished, session tickets) обязан уйти до возврата.
    co_await flush_outbound();

    {
      auto lock = co_await ssl_mutex_.lock_scoped();
      if (auto protocol = session_->alpn_protocol()) {
        alpn_protocol_.emplace(*protocol);
      }
      negotiated_version_ = session_->negotiated_version();
    }
  } catch (const error& err) {
    failure = std::current_exception();
    flush_alert = err.kind() != error_kind::unexpected_eof &&
                  err.kind() != error_kind::backend_unavailable;
  } catch (...) {
    failure = std::current_exception();
  }

  if (failure) {
    // Best-effort: backend мог сформировать alert (например, certificate_required)
    // перед ошибкой handshake — отправляем его пиру до закрытия потока.
    if (flush_alert) {
      try {
        co_await flush_outbound();
      } catch (...) {
      }
    }
    mark_failed();
    std::rethrow_exception(failure);
  }

  co_return;
}


awaitable<bool> ssl_session_impl::fill_inbound(std::span<std::byte> buffer) {
  auto inbound_lock = co_await inbound_mutex_.lock_scoped();
  const std::size_t bytes_read = co_await inner_->read(buffer);
  if (bytes_read == 0) {
    co_return false;
  }

  auto ssl_lock = co_await ssl_mutex_.lock_scoped();
  session_->feed_inbound(buffer.first(bytes_read));
  co_return true;
}


awaitable<void> ssl_session_impl::flush_outbound() {
  std::array<std::byte, 16 * 1024> buffer;
  auto outbound_lock = co_await outbound_mutex_.lock_scoped();

  while (true) {
    std::size_t bytes = 0;
    {
      auto ssl_lock = co_await ssl_mutex_.lock_scoped();
      if (!session_->has_outbound()) {
        break;
      }
      bytes = session_->drain_outbound(buffer);
    }

    if (bytes == 0) {
      break;
    }

    co_await inner_->write_all(std::span{buffer}.first(bytes));
  }
}


awaitable<std::size_t> ssl_session_impl::read(std::span<std::byte> buffer) {
  check_active();
  if (buffer.empty()) {
    co_return 0;
  }

  std::array<std::byte, 16 * 1024> inbound;
  std::exception_ptr failure;
  bool flush_alert = false;

  try {
    while (true) {
      backend_io_result result;
      {
        auto lock = co_await ssl_mutex_.lock_scoped();
        result = session_->read(buffer);
      }

      switch (result.status) {
      case backend_io_status::ok:
        co_await flush_outbound();
        co_return result.bytes;
      case backend_io_status::closed:
        co_return 0;
      case backend_io_status::want_write:
        co_await flush_outbound();
        break;
      case backend_io_status::want_read:
        co_await flush_outbound();
        if (!co_await fill_inbound(inbound)) {
          throw unexpected_eof_error("unexpected EOF while reading TLS stream");
        }
        break;
      }
    }
  } catch (const error& err) {
    failure = std::current_exception();
    flush_alert = err.kind() != error_kind::unexpected_eof &&
                  err.kind() != error_kind::backend_unavailable;
  } catch (...) {
    failure = std::current_exception();
  }

  if (failure) {
    if (flush_alert) {
      try {
        co_await flush_outbound();
      } catch (...) {
      }
    }
    mark_failed();
    std::rethrow_exception(failure);
  }
  co_return 0;
}


awaitable<std::size_t> ssl_session_impl::write(std::span<const std::byte> buffer) {
  check_active();
  if (buffer.empty()) {
    co_return 0;
  }

  std::array<std::byte, 16 * 1024> inbound;
  std::exception_ptr failure;
  bool flush_alert = false;

  try {
    while (true) {
      backend_io_result result;
      {
        auto lock = co_await ssl_mutex_.lock_scoped();
        result = session_->write(buffer);
      }

      switch (result.status) {
      case backend_io_status::ok:
        co_await flush_outbound();
        co_return result.bytes;
      case backend_io_status::closed:
        throw error(error_kind::protocol, "TLS connection is closed");
      case backend_io_status::want_write:
        co_await flush_outbound();
        break;
      case backend_io_status::want_read:
        co_await flush_outbound();
        if (!co_await fill_inbound(inbound)) {
          throw unexpected_eof_error("unexpected EOF while writing TLS stream");
        }
        break;
      }
    }
  } catch (const error& err) {
    failure = std::current_exception();
    flush_alert = err.kind() != error_kind::unexpected_eof &&
                  err.kind() != error_kind::backend_unavailable;
  } catch (...) {
    failure = std::current_exception();
  }

  if (failure) {
    if (flush_alert) {
      try {
        co_await flush_outbound();
      } catch (...) {
      }
    }
    mark_failed();
    std::rethrow_exception(failure);
  }
  co_return 0;
}


awaitable<void> ssl_session_impl::flush() {
  check_active();
  try {
    co_await flush_outbound();
  } catch (...) {
    mark_failed();
    throw;
  }
  co_return;
}


awaitable<void> ssl_session_impl::shutdown() {
  const state current = state_.load(std::memory_order_acquire);
  if (current == state::shutdown_done || current == state::failed) {
    co_return;
  }

  try {
    while (true) {
      backend_io_result result;
      {
        auto lock = co_await ssl_mutex_.lock_scoped();
        result = session_->shutdown();
      }

      if (result.status == backend_io_status::ok ||
          result.status == backend_io_status::closed) {
        break;
      }
      if (result.status == backend_io_status::want_write) {
        co_await flush_outbound();
        continue;
      }
      // want_read: не ждём ответный close_notify, достаточно отправить свой.
      break;
    }

    co_await flush_outbound();
    state_.store(state::shutdown_done, std::memory_order_release);
  } catch (...) {
    mark_failed();
    throw;
  }
}


std::optional<std::string_view> ssl_session_impl::alpn_protocol() const noexcept {
  if (!alpn_protocol_) {
    return std::nullopt;
  }
  return std::string_view(*alpn_protocol_);
}


tls_version ssl_session_impl::negotiated_version() const {
  if (!session_) {
    throw logic_error("TLS session is not initialized");
  }
  return negotiated_version_;
}


void ssl_session_impl::check_active() const {
  const state current = state_.load(std::memory_order_acquire);
  if (current == state::failed) {
    throw logic_error("ssl_stream is in failed state");
  }
  if (current == state::shutdown_done) {
    throw logic_error("ssl_stream is shut down");
  }
}


void ssl_session_impl::mark_failed() noexcept {
  state_.store(state::failed, std::memory_order_release);
}


} // namespace detail


awaitable<ssl_stream> ssl_stream::connect(
  io::rw_stream& inner,
  const client_context& context,
  client_options options
) {
  if (!context.impl_ || !context.impl_->backend) {
    throw invalid_argument("client_context is empty");
  }
  if (options.server_name.empty() && options.verify_hostname) {
    throw invalid_argument(
      "client_options::server_name cannot be empty when verify_hostname is enabled"
    );
  }

  auto session = context.impl_->backend->create_session();
  if (!session) {
    throw backend_unavailable_error("TLS backend returned an empty session");
  }

  auto impl = std::make_unique<detail::ssl_session_impl>(
    inner,
    context.impl_->backend,
    std::move(session)
  );
  co_await impl->handshake_client(std::move(options));
  co_return ssl_stream(std::move(impl));
}


awaitable<ssl_stream> ssl_stream::accept(
  io::rw_stream& inner,
  const server_context& context
) {
  if (!context.impl_ || !context.impl_->backend) {
    throw invalid_argument("server_context is empty");
  }

  auto session = context.impl_->backend->create_session();
  if (!session) {
    throw backend_unavailable_error("TLS backend returned an empty session");
  }

  auto impl = std::make_unique<detail::ssl_session_impl>(
    inner,
    context.impl_->backend,
    std::move(session)
  );
  co_await impl->handshake_server();
  co_return ssl_stream(std::move(impl));
}


ssl_stream::ssl_stream(std::unique_ptr<detail::ssl_session_impl> impl) noexcept
  : impl_(std::move(impl)) {
}


ssl_stream::~ssl_stream() = default;


ssl_stream::ssl_stream(ssl_stream&& rhs) noexcept = default;


ssl_stream& ssl_stream::operator=(ssl_stream&& rhs) noexcept = default;


awaitable<std::size_t> ssl_stream::read(std::span<std::byte> buffer) {
  if (!impl_) {
    throw logic_error("ssl_stream is moved-from");
  }
  co_return co_await impl_->read(buffer);
}


awaitable<std::size_t> ssl_stream::write(std::span<const std::byte> buffer) {
  if (!impl_) {
    throw logic_error("ssl_stream is moved-from");
  }
  co_return co_await impl_->write(buffer);
}


awaitable<void> ssl_stream::flush() {
  if (!impl_) {
    throw logic_error("ssl_stream is moved-from");
  }
  co_await impl_->flush();
}


awaitable<void> ssl_stream::shutdown() {
  if (!impl_) {
    throw logic_error("ssl_stream is moved-from");
  }
  co_await impl_->shutdown();
}


std::optional<std::string_view> ssl_stream::alpn_protocol() const noexcept {
  return impl_ ? impl_->alpn_protocol() : std::nullopt;
}


tls_version ssl_stream::negotiated_version() const {
  if (!impl_) {
    throw logic_error("ssl_stream is moved-from");
  }
  return impl_->negotiated_version();
}


} // namespace conserv::tls
