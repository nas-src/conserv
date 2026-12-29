export module conserv.http.server:router;

import std;
import conserv;
import conserv.http;
import conserv.ioc;
import :listener;
import :path_params;
import :request_context;
import :radix_tree;
import :handler_binder;


namespace conserv::http::server {


export
class route_group;


/// @brief Корутина-продолжение для передачи управления следующему слою `middleware` или обработчику маршрута.
export
using next_handler = std::function<
  awaitable<void>(request_context&, ioc::scope_context&)
>;


/// @brief Асинхронный промежуточный обработчик (`middleware`) в цепочке обработки HTTP-запроса.
///
/// Принимает контекст запроса, активный IoC-скоуп запроса и функцию вызова следующего слоя `next`.
/// Может выполнять действия до и после вызова `co_await next(ctx, scope)`, прерывать обработку
/// ранним вызовом `co_await ctx.reply(...)` или помещать объекты в `scope.put(...)`.
export
using middleware_fn = std::function<
  awaitable<void>(request_context&, ioc::scope_context&, next_handler)
>;


/// @brief HTTP-маршрутизатор на базе сжатого префиксного дерева (Radix Tree)
///        с поддержкой групп маршрутов, `middleware`, C++23 экстракторов и `conserv.ioc`.
///
/// @note Неявно или через метод `as_handler()` преобразуется в `listener::request_handler`.
///       Конфигурация маршрутов и `middleware` должна выполняться до запуска `listener::run()`.
///
/// @code
/// conserv::ioc::container di;
/// conserv::http::server::router app(di);
///
/// app.use(logging_middleware);
/// app.get("/health", [](request_context& ctx) -> awaitable<void> {
///   co_await ctx.reply(http::status::ok, "OK");
/// });
///
/// auto api = app.group("/api/v1");
/// api.use(auth_middleware);
/// api.get("/users/{id}", get_user_handler);
///
/// conserv::http::server::listener srv(std::move(tcp), app);
/// co_await srv.run();
/// @endcode
export
class router {
public:
  /// @brief Создаёт пустой маршрутизатор.
  router();

  /// @brief Создаёт маршрутизатор, привязанный к корневому IoC-контейнеру приложения.
  /// @param di Ссылка на корневой `conserv::ioc::container` (должен жить не меньше самого `router`).
  explicit router(ioc::container& di);

  router(const router&) = delete;
  router& operator=(const router&) = delete;

  /// @brief Добавляет глобальный `middleware`, применяемый ко всем маршрутам,
  ///        регистрируемым после этого вызова (включая дочерние группы).
  /// @param mw Функция промежуточной обработки запроса.
  /// @return Ссылка на `*this` для цепочки вызовов.
  router& use(middleware_fn mw);

  /// @brief Создаёт группу маршрутов с общим префиксом пути и унаследованными `middleware`.
  /// @param prefix Префикс пути группы, начинающийся с `'/'` (например, `"/api/v1"`).
  /// @return Объект `route_group` для регистрации маршрутов и локальных `middleware`.
  /// @throws conserv::invalid_argument Если `prefix` пуст или не начинается с `'/'`.
  route_group group(std::string_view prefix);

  /// @brief Регистрирует обработчик для произвольного HTTP-метода и шаблона пути.
  template <typename Handler>
  router& add_route(http::method method, std::string_view pattern, Handler&& handler) {
    register_route(
      method,
      pattern,
      middlewares_,
      detail::bind_route_handler(std::forward<Handler>(handler))
    );
    return *this;
  }

  /// @brief Регистрирует `GET`-маршрут.
  template <typename Handler>
  router& get(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::get, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `POST`-маршрут.
  template <typename Handler>
  router& post(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::post, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `PUT`-маршрут.
  template <typename Handler>
  router& put(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::put, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `DELETE`-маршрут.
  template <typename Handler>
  router& del(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::delete_, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `PATCH`-маршрут.
  template <typename Handler>
  router& patch(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::patch, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `HEAD`-маршрут.
  template <typename Handler>
  router& head(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::head, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `OPTIONS`-маршрут.
  template <typename Handler>
  router& options(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::options, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует пользовательский преобразователь исключений типа `Ex` в HTTP-ответ.
  ///
  /// Обработчики проверяются в порядке регистрации (более конкретные типы исключений
  /// следует регистрировать раньше базовых).
  template <typename Ex, typename Handler>
  router& exception_handler(Handler&& handler) {
    exception_handlers_.push_back(
      detail::bind_exception_handler<Ex>(std::forward<Handler>(handler))
    );
    return *this;
  }

  /// @brief Задаёт пользовательский обработчик для ответов `404 Not Found`.
  template <typename Handler>
  router& not_found(Handler&& handler) {
    not_found_handler_ = detail::bind_route_handler(std::forward<Handler>(handler));
    return *this;
  }

  /// @brief Выполняет диспетчеризацию входящего HTTP-запроса (совместимо с `listener::request_handler`).
  awaitable<void> operator()(request_context& ctx) const;

  /// @brief Возвращает объект `listener::request_handler` для передачи в `http::server::listener`.
  listener::request_handler as_handler() const;

private:
  friend class route_group;

  void register_route(
    http::method method,
    std::string_view full_pattern,
    const std::vector<middleware_fn>& chain_middlewares,
    detail::erased_route_handler leaf_handler
  );

  detail::erased_route_handler wrap_with_exception_handlers(
    detail::erased_route_handler leaf_handler
  ) const;

  static std::string join_paths(std::string_view prefix, std::string_view sub_pattern);

private:
  std::unique_ptr<ioc::container>               default_di_;
  ioc::container*                               di_ = nullptr;
  detail::radix_tree                            tree_;
  std::vector<middleware_fn>                    middlewares_;
  detail::erased_route_handler                  not_found_handler_;
  std::vector<detail::erased_exception_handler> exception_handlers_;
};


/// @brief Изолированная группа маршрутов с общим префиксом пути и собственным набором `middleware`.
///
/// Наследует `middleware` родительского `router` или родительской группы на момент создания.
/// Позволяет создавать вложенные подгруппы через `sub_group.group("/nested")`.
export
class route_group {
public:
  /// @brief Добавляет `middleware` только для маршрутов данной группы и её вложенных подгрупп.
  route_group& use(middleware_fn mw);

  /// @brief Создаёт вложенную подгруппу с добавлением `sub_prefix` к текущему префиксу группы.
  route_group group(std::string_view sub_prefix);

  /// @brief Регистрирует обработчик для произвольного HTTP-метода внутри группы.
  template <typename Handler>
  route_group& add_route(http::method method, std::string_view pattern, Handler&& handler) {
    const std::string full_pattern = router::join_paths(prefix_, pattern);
    router_->register_route(
      method,
      full_pattern,
      middlewares_,
      detail::bind_route_handler(std::forward<Handler>(handler))
    );
    return *this;
  }

  /// @brief Регистрирует `GET`-маршрут внутри группы.
  template <typename Handler>
  route_group& get(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::get, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `POST`-маршрут внутри группы.
  template <typename Handler>
  route_group& post(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::post, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `PUT`-маршрут внутри группы.
  template <typename Handler>
  route_group& put(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::put, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует `DELETE`-маршрут внутри группы.
  template <typename Handler>
  route_group& del(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::delete_, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует PATCH-маршрут внутри группы.
  template <typename Handler>
  route_group& patch(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::patch, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует HEAD-маршрут внутри группы.
  template <typename Handler>
  route_group& head(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::head, pattern, std::forward<Handler>(handler));
  }

  /// @brief Регистрирует OPTIONS-маршрут внутри группы.
  template <typename Handler>
  route_group& options(std::string_view pattern, Handler&& handler) {
    return add_route(http::method::options, pattern, std::forward<Handler>(handler));
  }

private:
  friend class router;

  route_group(
    router& r,
    std::string prefix,
    std::vector<middleware_fn> inherited_middlewares
  );

private:
  router*                    router_;
  std::string                prefix_;
  std::vector<middleware_fn> middlewares_;
};


} // namespace conserv::http::server