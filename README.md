# conserv

![C++23](https://img.shields.io/badge/C%20%2B%2B-23-blue)
![CMake](https://img.shields.io/badge/CMake-3.30%2B-064F8C)
![Platforms](https://img.shields.io/badge/platforms-macOS%20%7C%20Linux-lightgrey)

**English** | [Русский](README.ru.md)

An asynchronous **C++23** library built around C++20/23 coroutines and C++ modules (`import std;`, named modules). It provides an event loop, networking, HTTP server, serialization, dependency injection, databases, AMQP, cryptography, and logging — with no headers and no external runtime dependencies beyond the standard library and optional SQLite.

## Modules

| Module | Contents |
| --- | --- |
| **`conserv`** | Multi-threaded event loop `event_loop` (`kqueue` on macOS, `epoll` on Linux), worker runner `loop_runner`, lazy coroutines `task` / `awaitable<T>`, async generators `generator<T>`, cooperative cancellation (`std::stop_token`, `with_stop_token`, `with_timeout`), timers `sleep`, `semaphore`, `mutex`, `queue<T>`, OS signals `signal_set`, `thread_pool_executor`, and `uuid` (v4 / v7). |
| **`conserv.io`** | Non-blocking streams and sockets: `tcp_listener`, `tcp_stream`, `buffered_read_stream`, `buffered_write_stream`, `timeout_rw_stream`, `file_stream`, `generator_stream`. |
| **`conserv.http` / `conserv.http.server`** | HTTP/1.1 parser and server with a radix-tree router, route groups, middleware, typed extractors (`path_param`, `query_param`, `header_param`, `json_body`), IoC parameter injection, `access_logger`, static file serving (`serve_static`), optional TLS (`conserv.tls`), and Server-Sent Events (`sse_writer`). |
| **`conserv.tls`** | Asynchronous TLS streams over `io::rw_stream`: typed `client_context` / `server_context`, `ssl_stream::connect` / `accept`, ALPN, hostname/CA verification, mTLS, and graceful `close_notify` shutdown. OpenSSL backend is optional (`-DCONSERV_WITH_TLS=ON`). |
| **`conserv.schema`** | Zero-DOM serialization, deserialization, and declarative DTO validation for JSON, YAML, DB columns (`schema::db`), and dynamic `schema::value`. |
| **`conserv.ioc`** | Type-safe DI container with `scope::app`, `scope::request`, and `scope::transient`. |
| **`conserv.db` / `conserv.db.pg` / `conserv.db.sqlite`** | Async drivers and connection pools for PostgreSQL; SQLite is optional (`-DCONSERV_WITH_SQLITE=ON`). |
| **`conserv.amqp`** | Async AMQP 0-9-1 client (RabbitMQ / LavinMQ). |
| **`conserv.crypto` / `conserv.codec` / `conserv.jwt`** | `SHA-256`, `SHA-512`, `MD5`, `HMAC`, `PBKDF2`, Base64 / Base64URL, Hex, and JWT (`HS256` / `HS512`). |
| **`conserv.log`** | Async batched logging with file rotation and Syslog support. |

## Requirements

* **Compiler:** Clang 20+ with `libc++` and `import std;` support
* **Build system:** CMake 3.30+ and Ninja
* **Optional:** SQLite (`libsqlite3-dev` / `sqlite`), enabled with `-DCONSERV_WITH_SQLITE=ON` (default: `OFF`)
* **Optional:** OpenSSL 3.0+ for the `conserv.tls` backend, enabled with `-DCONSERV_WITH_TLS=ON` (default: `OFF`)

## Build

The repository ships CMake presets (`macos-debug`, `macos-release`, `linux-debug`, `linux-release`). Build output goes to `_build/<preset>`.

```sh
cmake --preset macos-debug      # or: linux-debug, macos-release, linux-release
cmake --build --preset macos-debug
```

Enable SQLite support at configure time:

```sh
cmake --preset macos-debug -DCONSERV_WITH_SQLITE=ON
```

## Tests

Tests use GoogleTest (fetched automatically during configure) and build into a single `conserv_tests` binary.

```sh
ctest --preset macos-debug
```

Run a single suite or test directly:

```sh
./_build/macos-debug/tests/conserv_tests --gtest_filter='uuid_test.*'
```

## Execution Model & Threading

* `event_loop` owns the ready-coroutine queue, timer heap, and OS poller (`kqueue` on macOS, `epoll` on Linux; no Windows backend). It can run on one thread via `loop.run()` or concurrently on multiple threads via `loop_runner` (default: hardware concurrency, minimum 1).
* `event_loop::current()` and all suspending primitives (`sleep`, timers, `queue`, `semaphore`, `mutex`) require an active `event_loop::run()` and throw `conserv::logic_error` outside it.
* A coroutine may resume on a different worker thread after any suspension. Do not rely on thread affinity or thread-local state across `co_await`; use `conserv::mutex` (async, does not block an OS thread) instead of `std::mutex` around suspending operations.
* Never block an event-loop worker with blocking I/O or CPU-heavy work. Offload it with `thread_pool_executor::submit(...)` (or the shared `thread_pool_executor::global()`); the coroutine resumes on its originating loop.
* `event_loop::spawn`, `schedule`, `stop`, `queue<T>`, and `semaphore` are thread-safe. `queue<T>` and `semaphore` work across threads (MPSC/MPMC).
* `event_loop::spawn(task)` is fire-and-forget: `cancelled_error` ends the root task cleanly, but any other unhandled exception calls `std::terminate()`. Catch failures in the root `task`; `awaitable<T>` propagates exceptions to its awaiter.
* Create `signal_set` in `main()` before starting `loop_runner`, so all worker threads inherit the blocked signal mask.

## Core Coroutines & Primitives

```cpp
import std;
import conserv;

using namespace std::chrono_literals;
using namespace conserv;

generator<int> range(int n) {
  for (int i = 0; i < n; ++i) {
    co_yield i;
  }
}

task producer(queue<int>& q) {
  for (int i = 0; i < 3; ++i) {
    co_await q.put(i);
  }
  q.close();
}

task pipeline() {
  queue<int> q(8);        // bounded queue: backpressure after 8 items
  semaphore sem(2);       // at most 2 concurrent holders

  event_loop::current().spawn(producer(q));

  {
    auto guard = co_await sem.acquire_scoped(); // RAII release
    while (auto value = co_await q.get()) {
      std::println("queued: {}", *value);
    }
  }

  auto gen = range(3);
  while (auto value = co_await gen.next()) {
    std::println("generated: {}", *value);
  }

  try {
    co_await with_timeout(sleep(500ms), 100ms);
  } catch (const timeout_error&) {
    std::println("timed out");
  }

  event_loop::current().stop();
}

int main() {
  event_loop loop;
  loop.spawn(pipeline());
  loop_runner runner(loop, 2);
  runner.wait();
}
```

## Errors & Cancellation

* `awaitable<T>` returns a value or propagates an exception to the `co_await` expression. `task` is a detached root coroutine: only `cancelled_error` is handled silently; everything else must be caught inside the task.
* Library exceptions derive from standard exception types and carry source context via `conserv::error_location::location()`: `conserv::runtime_error`, `system_error` (with `std::errc` / OS code), `timeout_error`, `logic_error`, `invalid_argument`, `out_of_range`, and `cancelled_error`.
* Cancellation is cooperative through `std::stop_token`. Attach a token to a root task with `loop.spawn(task, token)` or `with_stop_token(task, token)`; nested `awaitable`s and generators inherit it. Read it explicitly with `co_await current_stop_token()`.
* `with_stop_token(awaitable, token)` combines the parent token and the supplied token: either one cancels the operation. `cancelled_error` is the normal shutdown signal — catch it in long-lived handlers (as the SSE example does).
* `with_timeout(op, timeout)` arms a timer in the current event loop. On expiry it requests cancellation of `op` and throws `conserv::timeout_error`; parent cancellation throws `cancelled_error`; non-positive timeouts throw `timeout_error` immediately; user exceptions from `op` propagate unchanged.
* `sleep(ms)` is cancellable; `with_timeout` and `sleep` require an active `event_loop::run()`.

## Module Dependencies

Import only what you use; every module builds on `conserv` for core types.

* `conserv` — core only (standard library)
* `conserv.io`, `conserv.ioc`, `conserv.codec`, `conserv.crypto`, `conserv.log`, `conserv.db` — depend on `conserv`
* `conserv.http` — `conserv`, `conserv.io`
* `conserv.http.server` — `conserv`, `conserv.http`, `conserv.io`, `conserv.tls`, `conserv.schema`, `conserv.ioc`, `conserv.log`
* `conserv.tls` — `conserv`, `conserv.io` (backend implementation requires OpenSSL 3.0+ when `CONSERV_WITH_TLS=ON`)
* `conserv.schema` — `conserv`, `conserv.io`, `conserv.db`
* `conserv.db.pg` — `conserv`, `conserv.io`, `conserv.db`, `conserv.crypto`
* `conserv.db.sqlite` — `conserv`, `conserv.db` (optional, `-DCONSERV_WITH_SQLITE=ON`)
* `conserv.amqp` — `conserv`, `conserv.io`
* `conserv.jwt` — `conserv`, `conserv.codec`, `conserv.crypto`, `conserv.schema`

## Linux

The Linux presets use Clang, `-stdlib=libc++`, `lld`, static libraries (`BUILD_SHARED_LIBS=OFF`), ASan/UBSan in `linux-debug`, and LTO `-O3` in `linux-release`.

```sh
cmake --preset linux-debug -DCONSERV_WITH_SQLITE=ON
cmake --build --preset linux-debug
ctest --preset linux-debug
```

## Limitations & Project Status

* Version `0.1.0`: the API is unstable and there are no install/export rules or prebuilt packages. Use the library as a subdirectory or via `FetchContent`.
* Supported platforms: macOS (`kqueue`) and Linux (`epoll`). The Windows backend is not implemented (`WIN32` branch in `src/CMakeLists.txt` is empty).
* Keep the kqueue and epoll implementations in sync when changing event loop, TCP, or signal handling.
* PostgreSQL driver connects to an external PostgreSQL server and requires it at runtime.
* SQLite is optional and disabled by default; SQLite test sources are compiled only when `CONSERV_WITH_SQLITE=ON`.
* TLS is optional and disabled by default; `conserv.tls` API is always available, but without `CONSERV_WITH_TLS=ON` context creation throws `error` with kind `backend_unavailable`. With the OpenSSL backend enabled, OpenSSL 3.0+ can be linked statically (including with musl using `no-shared` / `no-module`).

## More Examples

### Schema & Validation

```cpp
import std;
import conserv;
import conserv.schema;

using namespace conserv;

struct account_dto {
  std::string                username;
  int                        age = 18;
  std::optional<std::string> promo;
};

template <>
struct schema::descriptor<account_dto> {
  static constexpr auto fields = std::make_tuple(
    schema::field("username", &account_dto::username,
      schema::non_empty(), schema::min_len(3), schema::max_len(20),
      schema::regex("[a-zA-Z0-9_]+")),
    schema::field("age", &account_dto::age,
      schema::default_value, schema::range(18, 120)),
    schema::field("promo", &account_dto::promo,
      schema::skip_if_null, schema::min_len(6), schema::regex("PROMO-[0-9]{4}"))
  );
};

int main() {
  auto user = schema::json::decode<account_dto>(R"({
    "username": "alice_42",
    "age": 29,
    "promo": "PROMO-2026"
  })");

  std::println("{}", schema::json::encode(user, {.pretty = true}));
  std::println("{}", schema::yaml::encode(user));

  try {
    (void)schema::json::decode<account_dto>(R"({"username": "x"})");
  } catch (const schema::field_validation_error& err) {
    std::println("{}: {}", err.field_name(), err.reason());
  }
}
```

### JWT

```cpp
import std;
import conserv;
import conserv.schema;
import conserv.jwt;

using namespace conserv;

struct token_claims {
  std::string sub;
  std::string role = "user";
};

template <>
struct schema::descriptor<token_claims> {
  static constexpr auto fields = std::make_tuple(
    schema::field("sub",  &token_claims::sub),
    schema::field("role", &token_claims::role, schema::default_value)
  );
};

int main() {
  constexpr std::string_view secret = "change-me-in-production";
  const token_claims claims{.sub = "user-42", .role = "admin"};

  const std::string token = jwt::encode(claims, secret, {
    .alg = jwt::algorithm::hs256,
    .key_id = "key-1",
  });

  const auto decoded = jwt::decode<token_claims>(token, secret, {
    .expected_alg = jwt::algorithm::hs256,
  });
  std::println("sub={} role={}", decoded.sub, decoded.role);

  try {
    (void)jwt::decode<token_claims>(token, "wrong-secret", {
      .expected_alg = jwt::algorithm::hs256,
    });
  } catch (const jwt::jwt_error& err) {
    std::println("rejected: {}", err.what());
  }
}
```

### Hashing & Encoding

```cpp
import std;
import conserv.codec;
import conserv.crypto;

int main() {
  const std::string sha256_hex = conserv::codec::hex::encode(
    conserv::crypto::sha256::compute("hello, conserv")
  );
  const std::string base64 = conserv::codec::base64::encode("hello, conserv");

  std::println("sha256={}", sha256_hex);
  std::println("base64={}", base64);
}
```

### Dependency Injection (IoC)

```cpp
import std;
import conserv;
import conserv.ioc;

using namespace conserv;

struct app_config {
  std::string dsn;
};

struct request_info {
  int id;
};

struct user_service {
  user_service(app_config& cfg, request_info& req)
    : dsn(cfg.dsn), request_id(req.id) {
  }

  std::string dsn;
  int         request_id;
};

template <>
struct ioc::provider<user_service>
  : ioc::auto_provider<user_service, ioc::scope::request,
                       app_config, request_info> {};

task app() {
  app_config cfg{.dsn = "postgres://localhost/app"};
  ioc::container di;
  di.put(cfg);

  request_info req{.id = 42};
  auto request_scope = di.make_scope(); // scope::request
  request_scope.put(req);

  auto& svc = co_await request_scope.get<user_service>();
  std::println("dsn={} request={}", svc.dsn, svc.request_id);

  event_loop::current().stop();
}

int main() {
  event_loop loop;
  loop.spawn(app());
  loop.run();
}
```

### Logging

```cpp
import std;
import conserv.log;

using namespace std::chrono_literals;
namespace log = conserv::log;

int main() {
  log::scoped_logger_runtime runtime({
    .min_level = log::level::debug,
    .flush_interval = 10ms,
    .sinks = {
      log::make_console_sink(),
      log::make_file_sink({
        .path = "logs/app.log",
        .max_file_size = 10 * 1024 * 1024,
        .max_files = 5,
      }),
    },
  });

  log::info("server started on port {}", 8080);
  auto& db_log = log::get_logger("db");
  db_log.debug("connection pool ready");
  log::flush();
}
```

## HTTP Server

```cpp
#include <csignal>

import std;
import conserv;
import conserv.io;
import conserv.ioc;
import conserv.log;
import conserv.schema;
import conserv.http;
import conserv.http.server;

using namespace std::chrono_literals;
using namespace conserv;
namespace server = http::server;

struct create_user_dto {
  std::string name;
  std::string email;
  int         age = 18;
};

template <>
struct schema::descriptor<create_user_dto> {
  static constexpr auto fields = std::make_tuple(
    schema::field("name",  &create_user_dto::name,  schema::min_len(2), schema::max_len(64)),
    schema::field("email", &create_user_dto::email, schema::regex(R"(.+@.+\..+)")),
    schema::field("age",   &create_user_dto::age,   schema::default_value, schema::range(18, 120))
  );
};

struct user_response {
  std::uint64_t id;
  std::string   name;
  std::string   email;
};

template <>
struct schema::descriptor<user_response> {
  static constexpr auto fields = std::make_tuple(
    schema::field("id",    &user_response::id),
    schema::field("name",  &user_response::name),
    schema::field("email", &user_response::email)
  );
};

class user_service {
public:
  user_response create(const create_user_dto& dto) {
    return {next_id_.fetch_add(1, std::memory_order_relaxed), dto.name, dto.email};
  }

  user_response find(std::uint64_t id) const {
    return {id, "Alice", "alice@example.com"};
  }

private:
  std::atomic<std::uint64_t> next_id_{1};
};

template <>
struct ioc::provider<user_service>
  : ioc::auto_provider<user_service, ioc::scope::app> {};

awaitable<server::json_response<user_response>> create_user_handler(
  server::json_body<create_user_dto> body,
  user_service& svc
) {
  co_return server::json_response{svc.create(*body), http::status::created};
}

awaitable<server::json_response<user_response>> get_user_handler(
  server::path_param<std::uint64_t, "id"> id,
  user_service& svc
) {
  co_return server::json_response{svc.find(*id)};
}

awaitable<void> events_handler(server::request_context& ctx) {
  auto sse = co_await server::sse_writer::open(ctx);
  co_await sse.comment("connected");
  for (int i = 0; i < 3; ++i) {
    co_await sse.send(std::format(R"({{"tick":{}}})", i), "tick", std::to_string(i));
    co_await sleep(500ms);
  }
}

task serve(server::listener& srv) {
  co_await srv.run();
}

int main() {
  log::scoped_logger_runtime runtime;
  signal_set signals{SIGINT, SIGTERM};

  ioc::container di;
  server::router app(di);
  app.use(server::access_logger());

  auto api = app.group("/api/v1");
  api.post("/users", create_user_handler);
  api.get("/users/{id}", get_user_handler);
  api.get("/events", events_handler);

  event_loop loop;
  server::listener srv(io::tcp_listener::bind(io::ip_address::any(), 8080), app);

  auto shutdown = [&]() -> task {
    const int sig = co_await signals.wait();
    log::info("received signal {}, shutting down", sig);
    srv.stop();
    loop.stop();
  };

  loop.spawn(serve(srv));
  loop.spawn(shutdown());

  log::info("listening on http://0.0.0.0:8080");
  loop_runner runner(loop, 4);
  runner.wait();
}
```

## PostgreSQL

```cpp
import std;
import conserv;
import conserv.db;
import conserv.db.pg;
import conserv.schema;

using namespace conserv;
namespace pg = db::pg;

struct user_record {
  uuid        id{};
  std::string email;
};

template <>
struct schema::descriptor<user_record> {
  static constexpr auto fields = std::make_tuple(
    schema::field("id",    &user_record::id),
    schema::field("email", &user_record::email)
  );
};

awaitable<void> create_and_fetch() {
  pg::pool pool({
    .connection = {
      .host     = "127.0.0.1",
      .port     = 5432,
      .user     = "postgres",
      .password = "postgres",
      .database = "app_db",
    },
    .max_connections = 8,
  });

  auto conn = co_await pool.acquire();
  auto tx = co_await conn.begin(pg::isolation_level::read_committed);

  const auto id = uuid::v7();
  co_await tx.execute(
    "INSERT INTO users (id, email) VALUES ($1, $2)",
    id,
    "alice@example.com"
  );

  if (auto found = co_await tx.query_one_as<user_record>(
    "SELECT id, email FROM users WHERE id = $1",
    id
  )) {
    std::println("user: {} ({})", found->email, found->id);
  }

  co_await tx.commit();
}
```

## RabbitMQ / AMQP

```cpp
import std;
import conserv;
import conserv.amqp;
import conserv.schema;

using namespace conserv;

struct order_event {
  uuid        order_id{};
  std::string status;
};

template <>
struct schema::descriptor<order_event> {
  static constexpr auto fields = std::make_tuple(
    schema::field("order_id", &order_event::order_id),
    schema::field("status",   &order_event::status)
  );
};

awaitable<void> publish_and_consume() {
  auto conn = co_await amqp::connection::connect({
    .host            = "127.0.0.1",
    .port            = 5672,
    .username        = "guest",
    .password        = "guest",
    .vhost           = "/",
    .connection_name = "orders-worker",
  });

  auto ch = co_await conn.open_channel();

  co_await ch.exchange_declare({
    .name    = "orders.events",
    .type    = amqp::exchange_type::topic,
    .durable = true,
  });
  co_await ch.queue_declare({.name = "orders.notifications", .durable = true});
  co_await ch.queue_bind({
    .queue       = "orders.notifications",
    .exchange    = "orders.events",
    .routing_key = "order.*",
  });

  const order_event evt{.order_id = uuid::v7(), .status = "paid"};
  co_await ch.publish(
    "orders.events",
    "order.paid",
    schema::json::encode(evt),
    {
      .properties = {
        .content_type = "application/json",
        .mode         = amqp::delivery_mode::persistent,
      }
    }
  );

  co_await ch.qos({.prefetch_count = 16});
  auto consumer = co_await ch.consume({.queue = "orders.notifications"});

  if (auto msg = co_await consumer.next()) {
    const auto decoded = schema::json::decode<order_event>(msg->body);
    std::println("order {} -> {}", decoded.order_id, decoded.status);
    co_await ch.ack(msg->delivery_tag);
  }

  co_await ch.close();
  co_await conn.close();
}
```

Complete programs live in [`examples/`](examples): HTTP server, HTTP client, and PostgreSQL.
