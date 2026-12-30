# conserv

![C++23](https://img.shields.io/badge/C%20%2B%2B-23-blue)
![CMake](https://img.shields.io/badge/CMake-3.30%2B-064F8C)
![Platforms](https://img.shields.io/badge/platforms-macOS%20%7C%20Linux-lightgrey)

[English](README.md) | **Русский**

Асинхронная библиотека на **C++23**, построенная вокруг корутин C++20/23 и модулей C++ (`import std;`, именованные модули). Предоставляет цикл событий, сеть, HTTP-сервер, сериализацию, DI, работу с базами данных, AMQP, криптографию и логирование — без заголовочных файлов и внешних runtime-зависимостей, кроме стандартной библиотеки и опционального SQLite.

## Модули

| Модуль | Содержимое |
| --- | --- |
| **`conserv`** | Многопоточный цикл событий `event_loop` (`kqueue` на macOS, `epoll` на Linux), пул рабочих потоков `loop_runner`, ленивые корутины `task` / `awaitable<T>`, асинхронные генераторы `generator<T>`, кооперативная отмена (`std::stop_token`, `with_stop_token`, `with_timeout`), таймеры `sleep`, `semaphore`, `mutex`, `queue<T>`, сигналы ОС `signal_set`, `thread_pool_executor` и `uuid` (v4 / v7). |
| **`conserv.io`** | Неблокирующие потоки и сокеты: `tcp_listener`, `tcp_stream`, `buffered_read_stream`, `buffered_write_stream`, `timeout_rw_stream`, `file_stream`, `generator_stream`. |
| **`conserv.http` / `conserv.http.server`** | HTTP/1.1 парсер и сервер с Radix-Tree роутером, группами маршрутов, middleware, типизированными экстракторами (`path_param`, `query_param`, `header_param`, `json_body`), DI-инъекцией аргументов обработчика, `access_logger`, раздачей статики (`serve_static`), опциональным TLS (`conserv.tls`) и поддержкой Server-Sent Events (`sse_writer`). |
| **`conserv.tls`** | Асинхронные TLS-потоки поверх `io::rw_stream`: типизированные `client_context` / `server_context`, `ssl_stream::connect` / `accept`, ALPN, проверка имени/CA, mTLS и корректное закрытие через `close_notify`. Бэкенд OpenSSL опционален (`-DCONSERV_WITH_TLS=ON`). |
| **`conserv.schema`** | Zero-DOM сериализация, десериализация и декларативная валидация DTO для JSON, YAML, колонок БД (`schema::db`) и динамического `schema::value`. |
| **`conserv.ioc`** | Типобезопасный DI-контейнер со scope `scope::app`, `scope::request` и `scope::transient`. |
| **`conserv.db` / `conserv.db.pg` / `conserv.db.sqlite`** | Асинхронные драйверы и пулы соединений для PostgreSQL; SQLite опционален (`-DCONSERV_WITH_SQLITE=ON`). |
| **`conserv.amqp`** | Асинхронный клиент AMQP 0-9-1 (RabbitMQ / LavinMQ). |
| **`conserv.crypto` / `conserv.codec` / `conserv.jwt`** | `SHA-256`, `SHA-512`, `MD5`, `HMAC`, `PBKDF2`, Base64 / Base64URL, Hex и JWT (`HS256` / `HS512`). |
| **`conserv.log`** | Асинхронное батч-логирование с ротацией файлов и поддержкой Syslog. |

## Требования

* **Компилятор:** Clang 20+ с `libc++` и поддержкой `import std;`
* **Система сборки:** CMake 3.30+ и Ninja
* **Опционально:** SQLite (`libsqlite3-dev` / `sqlite`), включается через `-DCONSERV_WITH_SQLITE=ON` (по умолчанию `OFF`)
* **Опционально:** OpenSSL 3.0+ для бэкенда `conserv.tls`, включается через `-DCONSERV_WITH_TLS=ON` (по умолчанию `OFF`)

## Сборка

В репозитории есть CMake-пресеты (`macos-debug`, `macos-release`, `linux-debug`, `linux-release`). Артефакты сборки размещаются в `_build/<preset>`.

```sh
cmake --preset macos-debug      # или: linux-debug, macos-release, linux-release
cmake --build --preset macos-debug
```

Включение поддержки SQLite на этапе конфигурации:

```sh
cmake --preset macos-debug -DCONSERV_WITH_SQLITE=ON
```

## Тесты

Тесты используют GoogleTest (скачивается автоматически при конфигурации) и собираются в единый бинарник `conserv_tests`.

```sh
ctest --preset macos-debug
```

Запуск одного набора или теста напрямую:

```sh
./_build/macos-debug/tests/conserv_tests --gtest_filter='uuid_test.*'
```

## Модель исполнения и многопоточность

* `event_loop` владеет очередью готовых корутин, кучей таймеров и системным поллером (`kqueue` на macOS, `epoll` на Linux; бэкенда для Windows нет). Цикл может работать в одном потоке через `loop.run()` или параллельно в нескольких потоках через `loop_runner` (по умолчанию — число аппаратных потоков, минимум 1).
* `event_loop::current()` и все приостанавливающие примитивы (`sleep`, таймеры, `queue`, `semaphore`, `mutex`) требуют активного `event_loop::run()` и вне него выбрасывают `conserv::logic_error`.
* После любой приостановки корутина может возобновиться в другом рабочем потоке. Не полагайтесь на привязку к потоку и thread-local состояние через `co_await`; используйте `conserv::mutex` (асинхронный, не блокирует поток ОС) вместо `std::mutex` вокруг приостанавливающих операций.
* Не блокируйте рабочий поток цикла событий блокирующим вводом-выводом или тяжёлыми вычислениями. Выгружайте их через `thread_pool_executor::submit(...)` (или общий `thread_pool_executor::global()`); после завершения корутина возобновляется в исходном цикле.
* `event_loop::spawn`, `schedule`, `stop`, `queue<T>` и `semaphore` потокобезопасны. `queue<T>` и `semaphore` работают между потоками (MPSC/MPMC).
* `event_loop::spawn(task)` — фоновая задача без ожидания результата: `cancelled_error` штатно завершает корневую задачу, но любое другое необработанное исключение вызывает `std::terminate()`. Перехватывайте ошибки в корневой `task`; `awaitable<T>` пробрасывает исключения в `co_await`.
* Создавайте `signal_set` в `main()` до запуска `loop_runner`, чтобы все рабочие потоки унаследовали заблокированную маску сигналов.

## Базовые корутины и примитивы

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
  queue<int> q(8);        // ограниченная очередь: backpressure после 8 элементов
  semaphore sem(2);       // не более 2 одновременных владельцев

  event_loop::current().spawn(producer(q));

  {
    auto guard = co_await sem.acquire_scoped(); // освобождение через RAII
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

## Ошибки и отмена

* `awaitable<T>` возвращает значение или пробрасывает исключение в выражение `co_await`. `task` — отвязанная корневая корутина: молча обрабатывается только `cancelled_error`, всё остальное должно быть перехвачено внутри задачи.
* Исключения библиотеки наследуют стандартные типы и хранят место возникновения через `conserv::error_location::location()`: `conserv::runtime_error`, `system_error` (с `std::errc` / кодом ОС), `timeout_error`, `logic_error`, `invalid_argument`, `out_of_range` и `cancelled_error`.
* Отмена кооперативная, через `std::stop_token`. Токен привязывается к корневой задаче через `loop.spawn(task, token)` или `with_stop_token(task, token)`; вложенные `awaitable` и генераторы наследуют его. Получить токен явно можно через `co_await current_stop_token()`.
* `with_stop_token(awaitable, token)` объединяет родительский и переданный токены: отмена любого из них отменяет операцию. `cancelled_error` — штатный сигнал остановки; перехватывайте его в долгоживущих обработчиках (как в примере SSE).
* `with_timeout(op, timeout)` запускает таймер в текущем цикле событий. При истечении запрашивается отмена `op` и выбрасывается `conserv::timeout_error`; отмена родителя выбрасывает `cancelled_error`; неположительный таймаут сразу выбрасывает `timeout_error`; пользовательские исключения из `op` пробрасываются без изменений.
* `sleep(ms)` поддерживает отмену; `with_timeout` и `sleep` требуют активного `event_loop::run()`.

## Зависимости модулей

Импортируйте только необходимое; все модули опираются на `conserv` для базовых типов.

* `conserv` — только ядро (стандартная библиотека)
* `conserv.io`, `conserv.ioc`, `conserv.codec`, `conserv.crypto`, `conserv.log`, `conserv.db` — зависят от `conserv`
* `conserv.http` — `conserv`, `conserv.io`
* `conserv.http.server` — `conserv`, `conserv.http`, `conserv.io`, `conserv.tls`, `conserv.schema`, `conserv.ioc`, `conserv.log`
* `conserv.tls` — `conserv`, `conserv.io` (реализация бэкенда требует OpenSSL 3.0+ при `CONSERV_WITH_TLS=ON`)
* `conserv.schema` — `conserv`, `conserv.io`, `conserv.db`
* `conserv.db.pg` — `conserv`, `conserv.io`, `conserv.db`, `conserv.crypto`
* `conserv.db.sqlite` — `conserv`, `conserv.db` (опционально, `-DCONSERV_WITH_SQLITE=ON`)
* `conserv.amqp` — `conserv`, `conserv.io`
* `conserv.jwt` — `conserv`, `conserv.codec`, `conserv.crypto`, `conserv.schema`

## Linux

Linux-пресеты используют Clang, `-stdlib=libc++`, `lld`, статические библиотеки (`BUILD_SHARED_LIBS=OFF`), ASan/UBSan в `linux-debug` и LTO `-O3` в `linux-release`.

```sh
cmake --preset linux-debug -DCONSERV_WITH_SQLITE=ON
cmake --build --preset linux-debug
ctest --preset linux-debug
```

## Ограничения и статус проекта

* Версия `0.1.0`: API нестабилен, правил install/export и готовых пакетов нет. Подключайте библиотеку как подкаталог или через `FetchContent`.
* Поддерживаемые платформы: macOS (`kqueue`) и Linux (`epoll`). Бэкенд для Windows не реализован (ветка `WIN32` в `src/CMakeLists.txt` пуста).
* При изменениях цикла событий, TCP или обработки сигналов поддерживайте kqueue- и epoll-реализации синхронными.
* Драйвер PostgreSQL подключается к внешнему серверу PostgreSQL и требует его во время работы.
* SQLite опционален и отключён по умолчанию; исходники SQLite-тестов компилируются только при `CONSERV_WITH_SQLITE=ON`.
* TLS опционален и отключён по умолчанию; API `conserv.tls` доступен всегда, но без `CONSERV_WITH_TLS=ON` создание контекста выбрасывает `error` с видом `backend_unavailable`. При включённом бэкенде OpenSSL 3.0+ можно линковать статически (в том числе с musl через `no-shared` / `no-module`).

## Дополнительные примеры

### Схема и валидация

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

### Хеширование и кодирование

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

### Внедрение зависимостей (IoC)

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

### Логирование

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

## HTTP-сервер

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

Полные программы находятся в каталоге [`examples/`](examples): HTTP-сервер, HTTP-клиент и PostgreSQL.
