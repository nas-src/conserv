module conserv.http.server;

import std;
import conserv;
import conserv.io;
import conserv.tls;
import conserv.http;
import :request_context;


namespace conserv::http::server {
namespace {


struct drain_connections_awaiter {
  std::atomic<std::size_t>& active_count;
  std::mutex&               mutex;
  event_loop*&              loop_slot;
  std::coroutine_handle<>&  waiter_slot;

  bool await_ready() const noexcept {
    return active_count.load() == 0;
  }

  bool await_suspend(std::coroutine_handle<> caller) {
    auto& current_loop = event_loop::current();
    std::lock_guard lock(mutex);
    if (active_count.load() == 0) {
      return false;
    }
    loop_slot = &current_loop;
    waiter_slot = caller;
    return true;
  }

  void await_resume() const noexcept {}
};


} // namespace


listener::listener(io::tcp_listener tcp_listener, request_handler handler, listener_config config)
  : tcp_listener_(std::move(tcp_listener))
  , handler_(std::move(handler))
  , config_(config)
  , conn_semaphore_(static_cast<std::ptrdiff_t>(config.max_connections)) {

  if (!handler_) {
    throw invalid_argument("listener request_handler cannot be empty");
  }
  if (config_.max_connections == 0) {
    throw invalid_argument("listener max_connections must be greater than 0");
  }
}


listener::listener(io::tcp_listener tcp_listener, const router& r, listener_config config)
  : listener(std::move(tcp_listener), r.as_handler(), std::move(config)) {
}


listener::~listener() {
  stop();
}


std::uint16_t listener::local_port() const {
  return tcp_listener_.local_port();
}


std::size_t listener::active_connections() const noexcept {
  return active_connections_.load();
}


void listener::stop() noexcept {
  stop_source_.request_stop();
}


awaitable<void> listener::run() {
  bool expected = false;
  if (!running_.compare_exchange_strong(expected, true)) {
    throw logic_error("listener::run() is already running");
  }

  scope_exit reset_running([this] noexcept {
    running_.store(false);
  });

  auto parent_token = co_await current_stop_token();
  std::optional<std::stop_callback<std::function<void()>>> forward_stop;
  if (parent_token.stop_possible()) {
    forward_stop.emplace(parent_token, [this] {
      stop_source_.request_stop();
    });
  }

  auto& loop = event_loop::current();
  const auto srv_token = stop_source_.get_token();

  while (!srv_token.stop_requested()) {
    try {
      auto guard = co_await with_stop_token(conn_semaphore_.acquire_scoped(), srv_token);
      auto client = co_await with_stop_token(tcp_listener_.accept(), srv_token);

      active_connections_.fetch_add(1);
      try {
        loop.spawn(with_stop_token(handle_connection(std::move(client), std::move(guard)), srv_token));
      } catch (...) {
        on_connection_finished();
        throw;
      }
    } catch (const cancelled_error&) {
      break;
    }
  }

  co_await drain_connections_awaiter{
    active_connections_,
    shutdown_mutex_,
    shutdown_loop_,
    shutdown_waiter_
  };
}


task listener::handle_connection(io::tcp_stream stream, semaphore_guard conn_guard) {
  (void)conn_guard;

  scope_exit finish_guard([this] noexcept {
    on_connection_finished();
  });

  io::timeout_rw_stream timed_stream(stream, config_.read_timeout, config_.write_timeout);

  if (config_.tls) {
    try {
      auto tls_stream = co_await accept_tls(timed_stream);
      co_await serve_connection(tls_stream);
      try {
        co_await tls_stream.shutdown();
      } catch (...) {
        // Соединение уже завершается: ошибки отправки close_notify не критичны.
      }
    } catch (...) {
      // Ошибки handshake/соединения не должны выходить из корневой task.
    }
    co_return;
  }

  co_await serve_connection(timed_stream);
}


awaitable<tls::ssl_stream> listener::accept_tls(io::rw_stream& stream) {
  if (config_.tls_handshake_timeout <= std::chrono::milliseconds::zero()) {
    co_return co_await tls::ssl_stream::accept(stream, *config_.tls);
  }
  co_return co_await with_timeout(
    tls::ssl_stream::accept(stream, *config_.tls),
    config_.tls_handshake_timeout
  );
}


awaitable<void> listener::serve_connection(io::rw_stream& stream) {
  request_context ctx(stream, config_.buffer_size);

  struct pending_error {
    http::status code;
    std::string  message;
  };

  while (true) {
    bool has_request = false;
    std::optional<pending_error> pending_err;

    try {
      has_request = co_await ctx.read_next_request(config_.max_header_size);
    } catch (const cancelled_error&) {
      break;
    } catch (const timeout_error&) {
      break;
    } catch (const http::http_error& err) {
      pending_err.emplace(err.status(), err.what());
    } catch (const invalid_argument& err) {
      pending_err.emplace(http::status::bad_request, err.what());
    } catch (const length_error&) {
      pending_err.emplace(http::status::uri_too_long, "Request headers too large");
    } catch (const system_error&) {
      break;
    }

    if (pending_err) {
      co_await try_send_error_response(ctx, pending_err->code, pending_err->message);
      break;
    }

    if (!has_request) {
      break;
    }

    try {
      co_await handler_(ctx);
    } catch (const http::http_error& err) {
      pending_err.emplace(err.status(), err.what());
    } catch (const cancelled_error&) {
      break;
    } catch (...) {
      pending_err.emplace(http::status::internal_error, "Internal Server Error");
    }

    if (pending_err) {
      co_await try_send_error_response(ctx, pending_err->code, pending_err->message);
      break;
    }

    try {
      if (!co_await ctx.finish_transaction(config_.max_drain_bytes)) {
        break;
      }
    } catch (...) {
      break;
    }
  }
}


void listener::on_connection_finished() noexcept {
  if (active_connections_.fetch_sub(1) == 1) {
    event_loop* loop = nullptr;
    std::coroutine_handle<> waiter;
    {
      std::lock_guard lock(shutdown_mutex_);
      loop = std::exchange(shutdown_loop_, nullptr);
      waiter = std::exchange(shutdown_waiter_, std::coroutine_handle<>{});
    }
    if (loop && waiter) {
      loop->schedule(waiter);
    }
  }
}


awaitable<void> listener::try_send_error_response(request_context& ctx, http::status code, std::string_view message) {
  try {
    if (!ctx.is_replied()) {
      ctx.response_headers().set(http::known_header::connection, "close");
      ctx.response_headers().set(http::known_header::content_type, "text/plain; charset=utf-8");
      co_await ctx.reply(code, message);
      co_await ctx.finish_transaction(0);
    }
  } catch (...) {
    // Игнорируем сетевые ошибки при отправке аварийного ответа
  }
}


} // namespace conserv::http::server
