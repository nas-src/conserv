module conserv.http.server;

import std;
import conserv;
import conserv.http;
import conserv.ioc;
import :router;
import :request_context;
import :path_params;
import :listener;


namespace conserv::http::server {
namespace {


std::string build_allow_header(const std::vector<detail::radix_tree::method_entry>& entries) {
  std::string allow;
  bool has_get = false;
  bool has_head = false;

  for (const auto& entry : entries) {
    if (!allow.empty()) {
      allow.append(", ");
    }
    std::format_to(std::back_inserter(allow), "{}", entry.method);
    if (entry.method == http::method::get) {
      has_get = true;
    } else if (entry.method == http::method::head) {
      has_head = true;
    }
  }

  if (has_get && !has_head) {
    if (!allow.empty()) {
      allow.append(", ");
    }
    allow.append("HEAD");
  }

  return allow;
}


detail::erased_route_handler compose_chain(
  const std::vector<middleware_fn>& middlewares,
  detail::erased_route_handler leaf
) {
  detail::erased_route_handler current = std::move(leaf);

  for (auto it = middlewares.rbegin(); it != middlewares.rend(); ++it) {
    middleware_fn mw = *it;
    next_handler next = std::move(current);
    current = [mw = std::move(mw), next = std::move(next)](
      request_context& ctx,
      ioc::scope_context& scope
    ) -> awaitable<void> {
      co_await mw(ctx, scope, next);
    };
  }

  return current;
}


} // namespace


router::router()
  : default_di_(std::make_unique<ioc::container>())
  , di_(default_di_.get()) {
}


router::router(ioc::container& di)
  : di_(&di) {
}


router& router::use(middleware_fn mw) {
  if (!mw) {
    throw invalid_argument("middleware function cannot be empty");
  }
  middlewares_.push_back(std::move(mw));
  return *this;
}


route_group router::group(std::string_view prefix) {
  if (prefix.empty() || prefix.front() != '/') {
    throw invalid_argument("route group prefix must start with '/'");
  }
  return route_group(*this, std::string(prefix), middlewares_);
}


std::string router::join_paths(std::string_view prefix, std::string_view sub_pattern) {
  if (prefix.empty() || prefix.front() != '/') {
    throw invalid_argument("route group prefix must start with '/'");
  }
  if (sub_pattern.empty()) {
    return std::string(prefix);
  }
  if (sub_pattern.front() != '/') {
    throw invalid_argument("sub-route pattern must start with '/'");
  }

  std::string result(prefix);
  while (result.size() > 1 && result.back() == '/') {
    result.pop_back();
  }

  if (sub_pattern == "/") {
    return result;
  }

  if (result == "/") {
    return std::string(sub_pattern);
  }

  result.append(sub_pattern);
  return result;
}


void router::register_route(
  http::method method,
  std::string_view full_pattern,
  const std::vector<middleware_fn>& chain_middlewares,
  detail::erased_route_handler leaf_handler
) {
  auto guarded_leaf = wrap_with_exception_handlers(std::move(leaf_handler));
  auto composed = compose_chain(chain_middlewares, std::move(guarded_leaf));
  tree_.insert(method, full_pattern, std::move(composed));
}


detail::erased_route_handler router::wrap_with_exception_handlers(
  detail::erased_route_handler leaf_handler
) const {
  return [this, leaf = std::move(leaf_handler)](request_context& ctx, ioc::scope_context& scope) -> awaitable<void> {
    std::exception_ptr caught_exception;
    try {
      co_await leaf(ctx, scope);
      co_return;
    } catch (const cancelled_error&) {
      throw;
    } catch (...) {
      if (exception_handlers_.empty()) {
        throw;
      }
      caught_exception = std::current_exception();
    }

    for (const auto& ex_handler : exception_handlers_) {
      if (co_await ex_handler(ctx, scope, caught_exception)) {
        co_return;
      }
    }

    std::rethrow_exception(caught_exception);
  };
}


awaitable<void> router::operator()(request_context& ctx) const {
  auto req_scope = di_->make_scope(ioc::scope::request);
  req_scope.put(ctx);
  req_scope.put(req_scope);

  const auto match = tree_.lookup(ctx.method(), ctx.path(), ctx.path_params_);

  if (match.match_status == detail::radix_tree::match_result::status::found &&
      match.handler != nullptr) {
    co_await (*match.handler)(ctx, req_scope);
    co_return;
  }

  if (match.match_status == detail::radix_tree::match_result::status::method_not_allowed &&
      match.allowed_methods != nullptr) {
    const std::string allow_val = build_allow_header(*match.allowed_methods);
    if (!allow_val.empty()) {
      ctx.response_headers().set(http::known_header::allow, allow_val);
    }

    if (ctx.method() == http::method::options) {
      co_await ctx.reply(http::status::no_content);
      co_return;
    }

    co_await ctx.reply(http::status::method_not_allowed);
    co_return;
  }

  if (not_found_handler_) {
    auto guarded_404 = wrap_with_exception_handlers(not_found_handler_);
    auto composed_404 = compose_chain(middlewares_, std::move(guarded_404));
    co_await composed_404(ctx, req_scope);
    co_return;
  }

  co_await ctx.reply(http::status::not_found);
}


listener::request_handler router::as_handler() const {
  return [this](request_context& ctx) -> awaitable<void> {
    co_await (*this)(ctx);
  };
}


route_group::route_group(
  router& r,
  std::string prefix,
  std::vector<middleware_fn> inherited_middlewares
)
  : router_(&r)
  , prefix_(std::move(prefix))
  , middlewares_(std::move(inherited_middlewares)) {
}


route_group& route_group::use(middleware_fn mw) {
  if (!mw) {
    throw invalid_argument("middleware function cannot be empty");
  }
  middlewares_.push_back(std::move(mw));
  return *this;
}


route_group route_group::group(std::string_view sub_prefix) {
  return route_group(*router_, router::join_paths(prefix_, sub_prefix), middlewares_);
}


} // namespace conserv::http::server
