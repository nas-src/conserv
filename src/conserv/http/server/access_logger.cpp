module conserv.http.server;

import std;
import conserv;
import conserv.http;
import conserv.log;
import conserv.ioc;
import :router;
import :request_context;
import :access_logger;


namespace conserv::http::server {


middleware_fn access_logger(access_logger_config config) {
  return [cfg = std::move(config)](request_context& ctx, ioc::scope_context& scope, next_handler next) -> awaitable<void> {
    const std::string_view path = ctx.path();
    for (const auto& skip : cfg.skip_paths) {
      if (path == skip) {
        co_await next(ctx, scope);
        co_return;
      }
    }

    const auto start = std::chrono::steady_clock::now();

    auto log_entry = [&](
      log::level lvl,
      std::uint16_t code,
      std::string_view err_msg = {},
      std::source_location loc = std::source_location{}
    ) {
      const auto elapsed = std::chrono::steady_clock::now() - start;
      const double duration_ms =
        std::chrono::duration<double, std::milli>(elapsed).count();

      auto& logger = log::get_logger(cfg.logger_name);
      if (!logger.is_enabled(lvl)) {
        return;
      }

      if (err_msg.empty()) {
        logger.write_with_location(
          lvl,
          loc,
          "{} {} -> {} ({:.2f} ms)",
          ctx.method(),
          ctx.target(),
          code,
          duration_ms
        );
      } else {
        logger.write_with_location(
          lvl,
          loc,
          "{} {} -> {} ({:.2f} ms) error=\"{}\"",
          ctx.method(),
          ctx.target(),
          code,
          duration_ms,
          err_msg
        );
      }
    };

    try {
      co_await next(ctx, scope);
    } catch (const http::http_error& ex) {
      const auto code = static_cast<std::uint16_t>(ex.status());
      const auto lvl = code >= 500 ? cfg.server_error_level : cfg.client_error_level;
      log_entry(lvl, code, ex.what(), ex.location());
      throw;
    } catch (const std::exception& ex) {
      const auto* err_loc = dynamic_cast<const conserv::error_location*>(&ex);
      const auto loc = err_loc ? err_loc->location() : std::source_location{};
      log_entry(cfg.server_error_level, static_cast<std::uint16_t>(http::status::internal_error), ex.what(), loc);
      throw;
    } catch (...) {
      log_entry(cfg.server_error_level, static_cast<std::uint16_t>(http::status::internal_error), "unknown exception");
      throw;
    }

    const auto status = ctx.response_status();
    const auto code = static_cast<std::uint16_t>(status);

    log::level lvl = cfg.success_level;
    if (code >= 500) {
      lvl = cfg.server_error_level;
    } else if (code >= 400) {
      lvl = cfg.client_error_level;
    }

    log_entry(lvl, code);
  };
}


} // namespace conserv::http::server
