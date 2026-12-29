export module conserv.http.server:handler_binder;

import std;
import conserv;
import conserv.ioc;
import :request_context;
import :into_response;
import :from_request;


namespace conserv::http::server::detail {


using erased_route_handler = std::function<
  awaitable<void>(request_context&, ioc::scope_context&)
>;


using erased_exception_handler = std::function<
  awaitable<bool>(request_context&, ioc::scope_context&, std::exception_ptr)
>;


template <typename Arg>
decltype(auto) resolve_handler_arg(request_context& ctx, ioc::scope_context& scope) {
  using clean_t = std::remove_cvref_t<Arg>;
  if constexpr (extractor<clean_t>) {
    using extract_ret = decltype(clean_t::extract(ctx));
    if constexpr (is_awaitable_v<extract_ret>) {
      return clean_t::extract(ctx);
    } else {
      struct sync_extractor_awaiter {
        request_context& req_ctx;

        bool await_ready() const noexcept {
          return true;
        }

        void await_suspend(std::coroutine_handle<>) const noexcept {}

        clean_t await_resume() {
          return clean_t::extract(req_ctx);
        }
      };
      return sync_extractor_awaiter{ctx};
    }
  } else {
    return scope.get<clean_t>();
  }
}


template <typename Arg>
using resolved_arg_t = std::conditional_t<
  extractor<std::remove_cvref_t<Arg>>,
  std::remove_cvref_t<Arg>,
  std::remove_cvref_t<Arg>&
>;


template <typename R>
concept responder = std::is_void_v<R> || requires(request_context& ctx, R&& r) {
  { into_response<std::remove_cvref_t<R>>::send(ctx, std::forward<R>(r)) } -> std::same_as<awaitable<void>>;
};


template <typename Fn, typename ArgsTuple, std::size_t... Is>
awaitable<void> invoke_route_handler_impl(
  Fn& fn,
  request_context& ctx,
  ioc::scope_context& scope,
  std::index_sequence<Is...>
) {
  auto args = std::tuple<resolved_arg_t<std::tuple_element_t<Is, ArgsTuple>>...>{
    (co_await resolve_handler_arg<std::tuple_element_t<Is, ArgsTuple>>(ctx, scope))...
  };

  using raw_ret = typename callable_traits<Fn>::return_type;

  if constexpr (is_awaitable_v<raw_ret>) {
    using inner_t = unwrap_awaitable_t<raw_ret>;
    if constexpr (std::is_void_v<inner_t>) {
      co_await std::apply(fn, args);
    } else {
      auto result = co_await std::apply(fn, args);
      co_await into_response<std::remove_cvref_t<inner_t>>::send(ctx, std::move(result));
    }
  } else if constexpr (std::is_void_v<raw_ret>) {
    std::apply(fn, args);
  } else {
    auto result = std::apply(fn, args);
    co_await into_response<std::remove_cvref_t<raw_ret>>::send(ctx, std::move(result));
  }
}


template <typename Handler>
erased_route_handler bind_route_handler(Handler&& handler) {
  using clean_fn = std::decay_t<Handler>;
  using traits = callable_traits<clean_fn>;
  using args_tuple = typename traits::args_tuple;
  using raw_ret = typename traits::return_type;
  using unwrapped_ret = unwrap_awaitable_t<raw_ret>;

  static_assert(
    responder<unwrapped_ret>,
    "HTTP route handler must return void, awaitable<T>, or a type specializing conserv::http::server::into_response<T>"
  );

  return [fn = std::forward<Handler>(handler)](
    request_context& ctx,
    ioc::scope_context& scope
  ) mutable -> awaitable<void> {
    co_await invoke_route_handler_impl<clean_fn, args_tuple>(
      fn,
      ctx,
      scope,
      std::make_index_sequence<std::tuple_size_v<args_tuple>>{}
    );
  };
}


template <typename Ex, typename Fn, typename ArgsTuple, std::size_t... Is>
awaitable<void> invoke_exception_handler_impl(
  Fn& fn,
  request_context& ctx,
  ioc::scope_context& scope,
  const Ex& ex,
  std::index_sequence<Is...>
) {
  auto resolve_ex_arg = [&]<typename Arg>() -> decltype(auto) {
    using raw_t = std::remove_cvref_t<Arg>;
    if constexpr (std::same_as<raw_t, Ex> || std::derived_from<Ex, raw_t>) {
      struct ref_awaiter {
        const Ex& ref;

        bool await_ready() const noexcept {
          return true;
        }

        void await_suspend(std::coroutine_handle<>) const noexcept {}

        const Ex& await_resume() const noexcept {
          return ref;
        }
      };
      return ref_awaiter{ex};
    } else {
      return resolve_handler_arg<Arg>(ctx, scope);
    }
  };

  auto args = std::tuple<
    std::conditional_t<
      std::same_as<std::remove_cvref_t<std::tuple_element_t<Is, ArgsTuple>>, Ex> ||
      std::derived_from<Ex, std::remove_cvref_t<std::tuple_element_t<Is, ArgsTuple>>>,
      const Ex&,
      resolved_arg_t<std::tuple_element_t<Is, ArgsTuple>>
    >...
  >{
    (co_await resolve_ex_arg.template operator()<std::tuple_element_t<Is, ArgsTuple>>())...
  };

  using raw_ret = typename callable_traits<Fn>::return_type;
  if constexpr (is_awaitable_v<raw_ret>) {
    using inner_t = unwrap_awaitable_t<raw_ret>;
    if constexpr (std::is_void_v<inner_t>) {
      co_await std::apply(fn, args);
    } else {
      auto result = co_await std::apply(fn, args);
      co_await into_response<std::remove_cvref_t<inner_t>>::send(ctx, std::move(result));
    }
  } else if constexpr (std::is_void_v<raw_ret>) {
    std::apply(fn, args);
  } else {
    auto result = std::apply(fn, args);
    co_await into_response<std::remove_cvref_t<raw_ret>>::send(ctx, std::move(result));
  }
}


template <typename Ex, typename Handler>
erased_exception_handler bind_exception_handler(Handler&& handler) {
  using clean_fn = std::decay_t<Handler>;
  using traits = callable_traits<clean_fn>;
  using args_tuple = typename traits::args_tuple;
  using raw_ret = typename traits::return_type;
  using unwrapped_ret = unwrap_awaitable_t<raw_ret>;

  static_assert(
    responder<unwrapped_ret>,
    "exception handler must return void, awaitable<T>, or a type specializing into_response<T>"
  );

  return [fn = std::forward<Handler>(handler)](
    request_context& ctx,
    ioc::scope_context& scope,
    std::exception_ptr eptr
  ) mutable -> awaitable<bool> {
    std::optional<awaitable<void>> pending_task;
    try {
      std::rethrow_exception(eptr);
    } catch (const Ex& ex) {
      pending_task.emplace(
        invoke_exception_handler_impl<Ex, clean_fn, args_tuple>(
          fn,
          ctx,
          scope,
          ex,
          std::make_index_sequence<std::tuple_size_v<args_tuple>>{}
        )
      );
    } catch (...) {
      co_return false;
    }

    if (pending_task.has_value()) {
      co_await std::move(*pending_task);
      co_return true;
    }
    co_return false;
  };
}


} // namespace conserv::http::server::detail