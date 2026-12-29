# conserv

[English](README.md) | **Русский**

Асинхронная библиотека на **C++23** (`import std;`, C++20/23 корутины).

## Модули библиотеки

* **`conserv`** — многопоточный цикл событий `event_loop` (`kqueue` на macOS, `epoll` на Linux), пул рабочих потоков `loop_runner`, ленивые корутины `task` / `awaitable<T>`, асинхронные генераторы `generator<T>`, кооперативная отмена (`std::stop_token`, `with_stop_token`, `with_timeout`), таймеры `sleep`, семафоры `semaphore`, мьютексы `mutex`, очереди `queue<T>`, сигналы ОС `signal_set`, пул синхронных задач `thread_pool_executor` и `uuid` (v4/v7).
* **`conserv.io`** — неблокирующие потоки и сокеты (`tcp_listener`, `tcp_stream`, `buffered_read_stream`, `buffered_write_stream`, `timeout_rw_stream`, `file_stream`, `generator_stream`).
* **`conserv.http` / `conserv.http.server`** — HTTP/1.1 парсер и сервер с Radix-Tree маршрутизатором, группами маршрутов `route_group`, `middleware`, типизированными экстракторами (`path_param`, `query_param`, `header_param`, `json_body`), DI-инъекцией параметров обработчика, `access_logger`, раздачей статики `serve_static` и поддержкой **Server-Sent Events (`sse_writer`)**.
* **`conserv.schema`** — Zero-DOM сериализация, десериализация и декларативная валидация DTO (`JSON`, `YAML`, колонки БД `schema::db` и динамический `schema::value`).
* **`conserv.ioc`** — типобезопасный DI-контейнер с поддержкой `scope::app`, `scope::request` и `scope::transient`.
* **`conserv.db` / `conserv.db.pg` / `conserv.db.sqlite`** — асинхронные драйверы и пулы соединений для **PostgreSQL** и **SQLite** (опционально, `-DCONSERV_WITH_SQLITE=ON`).
* **`conserv.amqp`** — асинхронный клиент AMQP 0-9-1 (RabbitMQ / LavinMQ).
* **`conserv.crypto` / `conserv.codec` / `conserv.jwt`** — `SHA-256`, `SHA-512`, `MD5`, `HMAC`, `PBKDF2`, `Base64` / `Base64URL`, `Hex` и `JWT` (`HS256` / `HS512`).
* **`conserv.log`** — асинхронное батч-логирование с ротацией файлов и поддержкой Syslog.

---

## Требования и сборка

* **Компилятор:** Clang 20+ (с `libc++` и поддержкой `import std;`)
* **Система сборки:** CMake 3.30+ и Ninja
* **Опционально:** `sqlite` / `libsqlite3-dev` (управляется CMake-опцией `CONSERV_WITH_SQLITE`, по умолчанию `ON`)

---

## Пример использования HTTP-сервера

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

// 1. DTO запроса и ответа с декларативной валидацией
struct create_user_request {
  std::string name;
  std::string email;
  int         age = 18;
};

template <>
struct schema::descriptor<create_user_request> {
  static constexpr auto fields = std::make_tuple(
    field("name",  &create_user_request::name,  min_len(2), max_len(64)),
    field("email", &create_user_request::email, regex(R"(.+@.+\..+)")),
    field("age",   &create_user_request::age,   range(18, 120), default_value)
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
    field("id",    &user_response::id),
    field("name",  &user_response::name),
    field("email", &user_response::email)
  );
};

// 2. Сервис приложения и его регистрация в conserv.ioc
class user_service {
public:
  user_response create(const create_user_request& req) {
    const auto id = next_id_.fetch_add(1, std::memory_order_relaxed);
    return user_response{.id = id, .name = req.name, .email = req.email};
  }

  std::optional<user_response> find(std::uint64_t id) const {
    if (id == 0) {
      return std::nullopt;
    }
    return user_response{.id = id, .name = "Alice", .email = "alice@example.com"};
  }

private:
  std::atomic<std::uint64_t> next_id_{1};
};

template <>
struct ioc::provider<user_service>
  : ioc::auto_provider<user_service, ioc::scope::app> {};

// 3. Обработчики маршрутов (аргументы извлекаются из запроса или IoC автоматически)
awaitable<server::json_response<user_response>> create_user_handler(
  server::json_body<create_user_request> body,
  user_service& svc
) {
  co_return server::json_response{svc.create(*body), http::status::created};
}

awaitable<server::json_response<user_response>> get_user_handler(
  server::path_param<std::uint64_t, "id"> id,
  user_service& svc
) {
  auto user = svc.find(*id);
  if (!user) {
    throw http::not_found_error("user not found");
  }
  co_return server::json_response{std::move(*user)};
}

awaitable<void> sse_events_handler(server::request_context& ctx) {
  auto sse = co_await server::sse_writer::open(ctx);
  co_await sse.comment("connected");

  for (int i = 1; i <= 3; ++i) {
    co_await sse.send(std::format(R"({{"tick":{}}})", i), "tick", std::to_string(i));
    co_await sleep(500ms);
  }
}

int main() {
  log::scoped_logger_runtime log_runtime;

  // Блокируем сигналы до запуска пула рабочих потоков
  signal_set signals{SIGINT, SIGTERM};

  ioc::container di;
  server::router app(di);

  app.use(server::access_logger());

  app.get("/health", [](server::request_context& ctx) -> awaitable<void> {
    co_await ctx.reply(http::status::ok, "OK");
  });

  auto api = app.group("/api/v1");
  api.post("/users", create_user_handler);
  api.get("/users/{id}", get_user_handler);
  api.get("/events", sse_events_handler);

  event_loop loop;
  auto tcp = io::tcp_listener::bind(io::ip_address::any(), 8080);
  server::listener srv(std::move(tcp), app);

  auto shutdown_task = [&]() -> task {
    const int sig = co_await signals.wait();
    log::info("Received signal {}, shutting down...", sig);
    srv.stop();
    loop.stop();
  };

  loop.spawn(srv.run());
  loop.spawn(shutdown_task());

  log::info("Server listening on http://0.0.0");
  loop_runner runner(loop, 4);
  runner.wait();
  return 0;
}
```

---

## Пример работы с PostgreSQL (`conserv.db.pg`)

```cpp
import std;
import conserv;
import conserv.db;
import conserv.db.pg;
import conserv.schema;

using namespace conserv;
namespace pg = db::pg;

struct user_profile {
  std::string theme = "dark";
  bool        notifications = true;
};

template <>
struct schema::descriptor<user_profile> {
  static constexpr auto fields = std::make_tuple(
    field("theme",         &user_profile::theme,         default_value),
    field("notifications", &user_profile::notifications, default_value)
  );
};

struct user_record {
  uuid                                  id{};
  std::string                           email;
  schema::db::json_column<user_profile> profile{};
};

template <>
struct schema::descriptor<user_record> {
  static constexpr auto fields = std::make_tuple(
    field("id",      &user_record::id),
    field("email",   &user_record::email),
    field("profile", &user_record::profile)
  );
};

awaitable<void> pg_example() {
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

  const auto user_id = uuid::v7();
  co_await tx.execute(
    "INSERT INTO users (id, email, profile) VALUES (\$1, \$2, \$3::jsonb)",
    user_id,
    "alice@example.com",
    schema::db::json_column{user_profile{.theme = "light", .notifications = true}}
  );

  if (auto found = co_await tx.query_one_as<user_record>(
    "SELECT id, email, profile FROM users WHERE id = \$1",
    user_id
  )) {
    std::println("User: {} ({}), theme: {}", found->email, found->id, found->profile.value.theme);
  }

  co_await tx.commit();
}
```

---

## Пример работы с RabbitMQ (`conserv.amqp`)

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
    field("order_id", &order_event::order_id),
    field("status",   &order_event::status)
  );
};

awaitable<void> amqp_example() {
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

  co_await ch.queue_declare({
    .name    = "orders.notifications",
    .durable = true,
  });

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
    std::println("Received order {} -> {}", decoded.order_id, decoded.status);
    co_await ch.ack(msg->delivery_tag);
  }
  co_await ch.close();
  co_await conn.close();
}
```