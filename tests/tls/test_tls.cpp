#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;
import conserv.tls;
import conserv.http;
import conserv.http.server;

#include "test_certs.hpp"
#include "test_support.hpp"

using namespace std::chrono_literals;
using conserv::awaitable;
using conserv::event_loop;
using conserv::task;
using conserv::timeout_error;
using conserv::io::ip_address;
using conserv::io::tcp_listener;
using conserv::io::tcp_stream;
using namespace conserv::tls;

static_assert(std::is_base_of_v<error, certificate_error>);
static_assert(std::is_base_of_v<certificate_error, hostname_mismatch_error>);
static_assert(std::is_base_of_v<error, unexpected_eof_error>);
static_assert(std::is_base_of_v<error, configuration_error>);
static_assert(std::is_base_of_v<error, backend_unavailable_error>);

namespace {


std::string pem(std::string_view value) {
  return std::string(value);
}


server_config make_server_config() {
  server_config config;
  config.certificate_chain_pem = pem(conserv_test_certs::server_cert_pem);
  config.private_key_pem = pem(conserv_test_certs::server_key_pem);
  config.ca_bundle_pem = pem(conserv_test_certs::ca_pem);
  config.client_verify = verify_mode::none;
  config.alpn_protocols = {"http/1.1"};
  return config;
}


client_config make_client_config(verify_mode mode = verify_mode::peer) {
  client_config config;
  config.ca_bundle_pem = pem(conserv_test_certs::ca_pem);
  config.use_system_ca = false;
  config.verify = mode;
  config.alpn_protocols = {"http/1.1"};
  return config;
}


client_config make_mtls_client_config() {
  client_config config = make_client_config();
  config.certificate_chain_pem = pem(conserv_test_certs::client_cert_pem);
  config.private_key_pem = pem(conserv_test_certs::client_key_pem);
  return config;
}


class eof_rw_stream final : public conserv::io::rw_stream {
public:
  awaitable<std::size_t> read(std::span<std::byte> /*buffer*/) override {
    co_return 0;
  }

  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    co_return buffer.size();
  }

  awaitable<void> flush() override {
    co_return;
  }
};


class pair_runner {
public:
  void start(
    std::function<awaitable<void>()> server_body,
    std::function<awaitable<void>()> client_body
  ) {
    loop_.spawn(run_slot(server_error_, std::move(server_body)));
    loop_.spawn(run_slot(client_error_, std::move(client_body)));
    loop_.run();
  }

  void rethrow_server_error() const {
    if (server_error_) {
      std::rethrow_exception(server_error_);
    }
  }

  void rethrow_client_error() const {
    if (client_error_) {
      std::rethrow_exception(client_error_);
    }
  }

  bool has_server_error() const noexcept {
    return static_cast<bool>(server_error_);
  }

  bool has_client_error() const noexcept {
    return static_cast<bool>(client_error_);
  }

private:
  task run_slot(
    std::exception_ptr& error,
    std::function<awaitable<void>()> body
  ) {
    try {
      co_await body();
    } catch (...) {
      error = std::current_exception();
    }
    if (--remaining_ == 0) {
      loop_.stop();
    }
  }

private:
  event_loop      loop_;
  int             remaining_ = 2;
  std::exception_ptr server_error_;
  std::exception_ptr client_error_;
};


} // namespace


TEST(tls_test, context_configuration_validation) {
  EXPECT_THROW(
    { [[maybe_unused]] server_context ctx(server_config{}); },
    conserv::invalid_argument
  );

  auto bad_version = make_server_config();
  bad_version.min_version = tls_version::tls_1_3;
  bad_version.max_version = tls_version::tls_1_2;
  EXPECT_THROW(
    { [[maybe_unused]] server_context ctx(bad_version); },
    conserv::invalid_argument
  );

  auto bad_alpn = make_server_config();
  bad_alpn.alpn_protocols = {std::string(256, 'x')};
  EXPECT_THROW(
    { [[maybe_unused]] server_context ctx(bad_alpn); },
    conserv::invalid_argument
  );

  auto bad_client = make_client_config();
  bad_client.certificate_chain_pem = pem(conserv_test_certs::client_cert_pem);
  EXPECT_THROW(
    { [[maybe_unused]] client_context ctx(bad_client); },
    conserv::invalid_argument
  );

  auto broken_pem = make_server_config();
  broken_pem.certificate_chain_pem = "not a pem";
  EXPECT_THROW(
    { [[maybe_unused]] server_context ctx(broken_pem); },
    configuration_error
  );

  EXPECT_NO_THROW({
    [[maybe_unused]] client_context client_ctx(make_client_config());
    [[maybe_unused]] server_context server_ctx(make_server_config());
  });
}


TEST(tls_test, client_server_echo_with_alpn_and_shutdown) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  server_context server_ctx(make_server_config());
  client_context client_ctx(make_client_config());

  const std::vector<std::byte> payload = [] {
    std::vector<std::byte> data(96 * 1024);
    for (std::size_t i = 0; i < data.size(); ++i) {
      data[i] = static_cast<std::byte>((i * 31u + 7u) & 0xFFu);
    }
    return data;
  }();

  std::vector<std::byte> received(payload.size());
  std::optional<std::string> server_alpn;
  std::optional<std::string> client_alpn;
  std::optional<tls_version> server_version;
  std::optional<tls_version> client_version;
  bool client_saw_eof = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      auto stream = co_await ssl_stream::accept(tcp, server_ctx);
      server_alpn = stream.alpn_protocol().transform([](std::string_view value) {
        return std::string(value);
      });
      server_version = stream.negotiated_version();

      co_await stream.read_exact(received);
      co_await stream.write_all(received);
      co_await stream.shutdown();
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      auto stream = co_await ssl_stream::connect(tcp, client_ctx, {
        .server_name = "localhost",
      });
      client_alpn = stream.alpn_protocol().transform([](std::string_view value) {
        return std::string(value);
      });
      client_version = stream.negotiated_version();

      co_await stream.write_all(payload);

      std::vector<std::byte> response(payload.size());
      co_await stream.read_exact(response);
      EXPECT_EQ(response, payload);

      std::array<std::byte, 1> tail{};
      client_saw_eof = (co_await stream.read(tail)) == 0;
      try {
        co_await stream.shutdown();
      } catch (...) {
        // Сервер уже отправил close_notify и мог закрыть TCP-соединение.
      }
    }
  );

  runner.rethrow_server_error();
  runner.rethrow_client_error();

  EXPECT_EQ(received, payload);
  ASSERT_TRUE(server_alpn.has_value());
  ASSERT_TRUE(client_alpn.has_value());
  EXPECT_EQ(*server_alpn, "http/1.1");
  EXPECT_EQ(*client_alpn, "http/1.1");
  ASSERT_TRUE(server_version.has_value());
  ASSERT_TRUE(client_version.has_value());
  EXPECT_EQ(*server_version, tls_version::tls_1_3);
  EXPECT_EQ(*client_version, tls_version::tls_1_3);
  EXPECT_TRUE(client_saw_eof);
}


TEST(tls_test, hostname_mismatch_is_reported) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  server_context server_ctx(make_server_config());
  client_context client_ctx(make_client_config());

  std::optional<error_kind> client_kind;
  bool got_hostname_mismatch_error = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      try {
        auto stream = co_await ssl_stream::accept(tcp, server_ctx);
        (void)stream;
      } catch (const error&) {
      }
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      try {
        auto stream = co_await ssl_stream::connect(tcp, client_ctx, {
          .server_name = "wrong.example",
        });
        (void)stream;
      } catch (const hostname_mismatch_error& err) {
        got_hostname_mismatch_error = true;
        client_kind = err.kind();
      }
    }
  );

  EXPECT_FALSE(runner.has_server_error());
  EXPECT_FALSE(runner.has_client_error());
  EXPECT_TRUE(got_hostname_mismatch_error);
  ASSERT_TRUE(client_kind.has_value());
  EXPECT_EQ(*client_kind, error_kind::hostname_mismatch);
}


TEST(tls_test, untrusted_certificate_is_reported) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  server_context server_ctx(make_server_config());

  auto client_config = make_client_config();
  client_config.ca_bundle_pem.clear();
  client_config.use_system_ca = false;
  client_context client_ctx(client_config);

  std::optional<error_kind> client_kind;
  bool got_certificate_error = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      try {
        auto stream = co_await ssl_stream::accept(tcp, server_ctx);
        (void)stream;
      } catch (const error&) {
      }
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      try {
        auto stream = co_await ssl_stream::connect(tcp, client_ctx, {
          .server_name = "localhost",
        });
        (void)stream;
      } catch (const certificate_error& err) {
        got_certificate_error = true;
        client_kind = err.kind();
      }
    }
  );

  EXPECT_FALSE(runner.has_server_error());
  EXPECT_FALSE(runner.has_client_error());
  EXPECT_TRUE(got_certificate_error);
  ASSERT_TRUE(client_kind.has_value());
  EXPECT_EQ(*client_kind, error_kind::certificate);
}


TEST(tls_test, verify_none_allows_mismatched_hostname) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  server_context server_ctx(make_server_config());
  auto client_config = make_client_config(verify_mode::none);
  client_config.ca_bundle_pem.clear();
  client_config.use_system_ca = false;
  client_context client_ctx(client_config);

  bool client_ok = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      auto stream = co_await ssl_stream::accept(tcp, server_ctx);
      std::array<std::byte, 4> buf{};
      co_await stream.read_exact(buf);
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      auto stream = co_await ssl_stream::connect(tcp, client_ctx, {
        .server_name = "wrong.example",
      });
      client_ok = true;
      const std::string message = "ping";
      co_await stream.write_all(std::as_bytes(std::span{message}));
    }
  );

  runner.rethrow_server_error();
  runner.rethrow_client_error();
  EXPECT_TRUE(client_ok);
}


TEST(tls_test, empty_server_name_rejected_when_verify_hostname_enabled) {
  client_context client_ctx(make_client_config());
  eof_rw_stream inner;
  bool got_invalid_argument = false;

  try {
    (void)run_sync(([&]() -> awaitable<void> {
      auto stream = co_await ssl_stream::connect(inner, client_ctx, {
        .verify_hostname = true,
        .server_name = "",
      });
      (void)stream;
    })());
  } catch (const conserv::invalid_argument&) {
    got_invalid_argument = true;
  }

  EXPECT_TRUE(got_invalid_argument);
}


TEST(tls_test, empty_server_name_allowed_when_verify_hostname_disabled) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  server_context server_ctx(make_server_config());
  client_context client_ctx(make_client_config());

  bool client_ok = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      auto stream = co_await ssl_stream::accept(tcp, server_ctx);
      std::array<std::byte, 4> buf{};
      co_await stream.read_exact(buf);
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      auto stream = co_await ssl_stream::connect(tcp, client_ctx, {
        .verify_hostname = false,
        .server_name = "",
      });
      client_ok = true;
      const std::string message = "ping";
      co_await stream.write_all(std::as_bytes(std::span{message}));
    }
  );

  runner.rethrow_server_error();
  runner.rethrow_client_error();
  EXPECT_TRUE(client_ok);
}


TEST(tls_test, mtls_requires_client_certificate) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  auto server_config = make_server_config();
  server_config.client_verify = verify_mode::require_peer;
  server_context server_ctx(server_config);

  client_context no_cert_ctx(make_client_config());

  bool server_rejected = false;
  bool client_failed = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      try {
        auto stream = co_await ssl_stream::accept(tcp, server_ctx);
        (void)stream;
      } catch (const error&) {
        server_rejected = true;
      }
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      try {
        auto stream = co_await ssl_stream::connect(tcp, no_cert_ctx, {
          .server_name = "localhost",
        });
        const std::string message = "ping";
        co_await stream.write_all(std::as_bytes(std::span{message}));
        std::array<std::byte, 4> buf{};
        (void)co_await stream.read(buf);
      } catch (const std::exception&) {
        client_failed = true;
      }
    }
  );

  EXPECT_FALSE(runner.has_server_error());
  EXPECT_FALSE(runner.has_client_error());
  EXPECT_TRUE(server_rejected);
  EXPECT_TRUE(client_failed);

  client_context mtls_ctx(make_mtls_client_config());
  bool mtls_ok = false;

  pair_runner mtls_runner;
  mtls_runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      auto stream = co_await ssl_stream::accept(tcp, server_ctx);
      std::array<std::byte, 4> buf{};
      co_await stream.read_exact(buf);
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      auto stream = co_await ssl_stream::connect(tcp, mtls_ctx, {
        .server_name = "localhost",
      });
      mtls_ok = true;
      const std::string message = "ping";
      co_await stream.write_all(std::as_bytes(std::span{message}));
    }
  );

  mtls_runner.rethrow_server_error();
  mtls_runner.rethrow_client_error();
  EXPECT_TRUE(mtls_ok);
}


TEST(tls_test, unexpected_eof_without_close_notify) {
  client_context client_ctx(make_client_config());
  eof_rw_stream inner;
  std::optional<error_kind> client_kind;
  bool got_unexpected_eof_error = false;

  try {
    (void)run_sync(([&]() -> awaitable<void> {
      auto stream = co_await ssl_stream::connect(inner, client_ctx, {
        .server_name = "localhost",
      });
      (void)stream;
    })());
  } catch (const unexpected_eof_error& err) {
    got_unexpected_eof_error = true;
    client_kind = err.kind();
  }

  EXPECT_TRUE(got_unexpected_eof_error);
  ASSERT_TRUE(client_kind.has_value());
  EXPECT_EQ(*client_kind, error_kind::unexpected_eof);
}


TEST(tls_test, handshake_timeout_cancels_connect) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  client_context client_ctx(make_client_config());
  bool timed_out = false;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      auto tcp = co_await listener.accept();
      std::array<std::byte, 1024> hello{};
      try {
        (void)co_await tcp.read(hello);
        // Не отвечаем; читаем до закрытия соединения клиентом после таймаута.
        while (co_await tcp.read(hello) > 0) {
        }
      } catch (...) {
      }
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      try {
        auto stream = co_await conserv::with_timeout(
          ssl_stream::connect(tcp, client_ctx, {
            .server_name = "localhost",
          }),
          50ms
        );
        (void)stream;
      } catch (const timeout_error&) {
        timed_out = true;
      }
      tcp.close();
    }
  );

  runner.rethrow_server_error();
  runner.rethrow_client_error();
  EXPECT_TRUE(timed_out);
}


TEST(tls_test, http_server_over_tls) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  auto server_ctx = std::make_shared<server_context>(make_server_config());
  conserv::http::server::listener_config server_config;
  server_config.tls = server_ctx;
  conserv::http::server::listener srv(
    std::move(listener),
    [](conserv::http::server::request_context& ctx) -> awaitable<void> {
      co_await ctx.reply(conserv::http::status::ok, "hello over tls");
    },
    server_config
  );

  client_context client_ctx(make_client_config());
  std::string response;

  pair_runner runner;
  runner.start(
    [&]() -> awaitable<void> {
      co_await srv.run();
    },
    [&]() -> awaitable<void> {
      auto tcp = co_await tcp_stream::connect(ip_address::loopback(), port);
      auto stream = co_await ssl_stream::connect(tcp, client_ctx, {
        .server_name = "localhost",
      });

      const std::string request =
        "GET / HTTP/1.1\r\n"
        "Host: localhost\r\n"
        "Connection: close\r\n"
        "\r\n";
      co_await stream.write_all(std::as_bytes(std::span{request}));

      std::array<std::byte, 4096> buf{};
      while (true) {
        const std::size_t n = co_await stream.read(buf);
        if (n == 0) {
          break;
        }
        response.append(
          reinterpret_cast<const char*>(buf.data()),
          n
        );
        if (response.find("hello over tls") != std::string::npos) {
          break;
        }
      }

      co_await stream.shutdown();
      srv.stop();
    }
  );

  runner.rethrow_server_error();
  runner.rethrow_client_error();
  EXPECT_NE(response.find("200 OK"), std::string::npos);
  EXPECT_NE(response.find("hello over tls"), std::string::npos);
}
