#include <gtest/gtest.h>

import std;
import conserv;
import conserv.ioc;

using conserv::awaitable;
using conserv::event_loop;
using conserv::sleep;
using conserv::ioc::auto_provider;
using conserv::ioc::container;
using conserv::ioc::provider;
using conserv::ioc::scope;


namespace {


template <typename T>
T run_sync(awaitable<T> coro) {
  event_loop loop;
  std::optional<T> result;
  std::exception_ptr err;

  auto tsk = [&]() -> conserv::task {
    try {
      result.emplace(co_await std::move(coro));
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };
  loop.spawn(tsk());

  loop.run();
  if (err) {
    std::rethrow_exception(err);
  }
  return std::move(*result);
}


void run_sync(awaitable<void> coro) {
  event_loop loop;
  std::exception_ptr err;

  auto tsk = [&]() -> conserv::task {
    try {
      co_await std::move(coro);
    } catch (...) {
      err = std::current_exception();
    }
    loop.stop();
  };

  loop.spawn(tsk());
  loop.run();
  if (err) {
    std::rethrow_exception(err);
  }
}


struct app_config {
  std::string dsn;
};


struct external_request_info {
  int request_id;
};


struct db_pool {
  static inline int constructions = 0;
  std::string dsn;

  explicit db_pool(const app_config& cfg) : dsn(cfg.dsn) {
    ++constructions;
  }
};


struct async_session {
  static inline int constructions = 0;
  std::string pool_dsn;
  int req_id;
};


struct transient_token {
  static inline int next_id = 0;
  int id;

  transient_token() : id(++next_id) {}
};


struct order_service {
  db_pool& pool;
  async_session& session;
  transient_token& token;

  order_service(db_pool& p, async_session& s, transient_token& t)
    : pool(p), session(s), token(t) {
  }
};


struct lifo_tracker {
  std::vector<std::string>* log = nullptr;
};


struct step_first {
  lifo_tracker* tracker;
  explicit step_first(lifo_tracker& t) : tracker(&t) {
    tracker->log->push_back("create:1");
  }
  step_first(step_first&& rhs) noexcept
    : tracker(std::exchange(rhs.tracker, nullptr)) {}
  ~step_first() {
    if (tracker) {
      tracker->log->push_back("destroy:1");
    }
  }
};


struct step_second {
  step_first& first;
  lifo_tracker* tracker;
  step_second(step_first& f, lifo_tracker& t) : first(f), tracker(&t) {
    tracker->log->push_back("create:2");
  }
  step_second(step_second&& rhs) noexcept
    : first(rhs.first), tracker(std::exchange(rhs.tracker, nullptr)) {}
  ~step_second() {
    if (tracker) {
      tracker->log->push_back("destroy:2");
    }
  }
};


// Проверка циклических зависимостей
struct cycle_b;
struct cycle_a {
  explicit cycle_a(cycle_b&) {}
};
struct cycle_b {
  explicit cycle_b(cycle_a&) {}
};


// Проверка запроса request-зависимости из app-скоупа
struct request_only_service {};

// Незарегистрированный тип
struct unregistered_service {};


} // namespace


template <>
struct conserv::ioc::provider<db_pool>
  : conserv::ioc::auto_provider<db_pool, conserv::ioc::scope::app, app_config> {};

template <>
struct conserv::ioc::provider<async_session> {
  static constexpr auto lifetime = conserv::ioc::scope::request;

  static awaitable<async_session> create(db_pool& pool, external_request_info& req) {
    co_await sleep(std::chrono::milliseconds{2});
    ++async_session::constructions;
    co_return async_session{pool.dsn, req.request_id};
  }
};

template <>
struct conserv::ioc::provider<transient_token>
  : conserv::ioc::auto_provider<transient_token, conserv::ioc::scope::transient> {};

template <>
struct conserv::ioc::provider<order_service>
  : conserv::ioc::auto_provider<order_service, conserv::ioc::scope::request, db_pool, async_session, transient_token> {};

template <>
struct conserv::ioc::provider<step_first>
  : conserv::ioc::auto_provider<step_first, conserv::ioc::scope::request, lifo_tracker> {};

template <>
struct conserv::ioc::provider<step_second>
  : conserv::ioc::auto_provider<step_second, conserv::ioc::scope::request, step_first, lifo_tracker> {};

template <>
struct conserv::ioc::provider<cycle_a>
  : conserv::ioc::auto_provider<cycle_a, conserv::ioc::scope::request, cycle_b> {};

template <>
struct conserv::ioc::provider<cycle_b>
  : conserv::ioc::auto_provider<cycle_b, conserv::ioc::scope::request, cycle_a> {};

template <>
struct conserv::ioc::provider<request_only_service> {
  static constexpr auto lifetime = conserv::ioc::scope::request;
  static request_only_service create() { return {}; }
};


TEST(ioc_test, resolves_app_request_and_transient_lifetimes_properly) {
  db_pool::constructions = 0;
  async_session::constructions = 0;
  transient_token::next_id = 0;

  run_sync([]() -> awaitable<void> {
    app_config cfg{.dsn = "postgres://localhost/app"};
    container ioc;
    ioc.put(cfg);

    // Первый запрос
    {
      external_request_info req1{.request_id = 101};
      auto scope1 = ioc.make_scope(scope::request);
      scope1.put(req1);

      auto& svc1 = co_await scope1.get<order_service>();
      auto& sess1_again = co_await scope1.get<async_session>();
      auto& tok1_again = co_await scope1.get<transient_token>();

      EXPECT_EQ(svc1.pool.dsn, "postgres://localhost/app");
      EXPECT_EQ(svc1.session.req_id, 101);
      // В рамках одного request-скоупа request-зависимость кэшируется
      EXPECT_EQ(&svc1.session, &sess1_again);
      // transient создаёт новый экземпляр при каждом get<T>()
      EXPECT_NE(&svc1.token, &tok1_again);
      EXPECT_EQ(db_pool::constructions, 1);
      EXPECT_EQ(async_session::constructions, 1);
    }

    // Второй запрос — app-синглтон переиспользуется, request-зависимость создаётся заново
    {
      external_request_info req2{.request_id = 202};
      auto scope2 = ioc.make_scope(scope::request);
      scope2.put(req2);

      auto& svc2 = co_await scope2.get<order_service>();
      EXPECT_EQ(svc2.session.req_id, 202);
      EXPECT_EQ(db_pool::constructions, 1);
      EXPECT_EQ(async_session::constructions, 2);
    }
  }());
}


TEST(ioc_test, destroys_scoped_instances_in_lifo_order) {
  std::vector<std::string> events;
  lifo_tracker tracker{&events};

  run_sync([&]() -> awaitable<void> {
    container ioc;
    ioc.put(tracker);

    {
      auto req_scope = ioc.make_scope();
      auto& second = co_await req_scope.get<step_second>();
      (void)second;
      EXPECT_EQ(events, (std::vector<std::string>{"create:1", "create:2"}));
    }

    EXPECT_EQ(events, (std::vector<std::string>{"create:1", "create:2", "destroy:2", "destroy:1"}));
  }());
}


TEST(ioc_test, detects_circular_dependencies) {
  run_sync([]() -> awaitable<void> {
    container ioc;
    auto req_scope = ioc.make_scope();

    EXPECT_THROW(co_await req_scope.get<cycle_a>(), conserv::logic_error);
  }());
}


TEST(ioc_test, forbids_resolving_request_dependency_from_app_scope) {
  run_sync([]() -> awaitable<void> {
    container ioc;
    EXPECT_THROW(co_await ioc.get<request_only_service>(), conserv::logic_error);
  }());
}


TEST(ioc_test, throws_on_missing_provider_or_closed_scope) {
  run_sync([]() -> awaitable<void> {
    container ioc;
    EXPECT_THROW(ioc.make_scope(scope::app), conserv::invalid_argument);

    auto req_scope = ioc.make_scope();
    EXPECT_THROW(co_await req_scope.get<unregistered_service>(), conserv::logic_error);

    req_scope.close();
    int dummy = 42;
    EXPECT_THROW(req_scope.put(dummy), conserv::logic_error);
    EXPECT_THROW(co_await req_scope.get<transient_token>(), conserv::logic_error);
  }());
}
