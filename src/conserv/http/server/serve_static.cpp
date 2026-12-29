module conserv.http.server;

import std;
import conserv;
import conserv.io;
import conserv.http;
import :serve_static;


namespace conserv::http::server {
namespace {


struct transparent_string_hash {
  using is_transparent = void;

  std::size_t operator()(std::string_view sv) const noexcept {
    return std::hash<std::string_view>{}(sv);
  }
};


std::string_view detect_mime_type(const std::filesystem::path& file_path) {
  using mime_types_map = std::unordered_map<
    std::string,
    std::string_view,
    transparent_string_hash,
    std::equal_to<>
  >;

  static const mime_types_map mime_types = {
    {".html", "text/html"},
    {".htm",  "text/html"},
    {".css",  "text/css"},
    {".js",   "text/javascript"},
    {".mjs",  "text/javascript"},
    {".json", "application/json"},
    {".xml",  "application/xml"},
    {".txt",  "text/plain"},
    {".log",  "text/plain"},
    {".svg",  "image/svg+xml"},
    {".png",  "image/png"},
    {".jpg",  "image/jpeg"},
    {".jpeg", "image/jpeg"},
    {".gif",  "image/gif"},
    {".webp", "image/webp"},
    {".ico",  "image/x-icon"},
    {".woff", "font/woff"},
    {".woff2","font/woff2"},
    {".ttf",  "font/ttf"},
    {".pdf",  "application/pdf"},
    {".wasm", "application/wasm"},
    {".mp4",  "video/mp4"},
    {".webm", "video/webm"},
    {".zip",  "application/zip"},
  };

  std::string ext = file_path.extension().string();
  std::ranges::transform(ext, ext.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });

  if (const auto it = mime_types.find(std::string_view{ext}); it != mime_types.end()) {
    return it->second;
  }
  return "application/octet-stream";
}


std::optional<std::filesystem::path> resolve_safe_path(
  const std::filesystem::path& canonical_root,
  const std::filesystem::path& candidate
) {
  std::error_code ec;
  auto canonical_target = std::filesystem::weakly_canonical(candidate, ec);
  if (ec) {
    return std::nullopt;
  }

  auto rel = std::filesystem::relative(canonical_target, canonical_root, ec);
  if (ec || rel.empty() || *rel.begin() == "..") {
    return std::nullopt;
  }

  return canonical_target;
}


bool has_hidden_component(const std::filesystem::path& rel_path) {
  for (const auto& part : rel_path) {
    const auto s = part.native();
    if (!s.empty() && s.front() == '.' && s != "." && s != "..") {
      return true;
    }
  }
  return false;
}


} // namespace


listener::request_handler serve_static(
  std::filesystem::path root_dir,
  static_files_config config
) {
  std::error_code ec;
  auto canonical_root = std::filesystem::weakly_canonical(root_dir, ec);
  if (ec) {
    throw invalid_argument(std::format("invalid static files root directory: '{}'", root_dir.string()));
  }

  auto handler = [root = std::move(canonical_root), cfg = std::move(config)](request_context& ctx) -> awaitable<void> {
    if (ctx.method() != http::method::get && ctx.method() != http::method::head) {
      ctx.response_headers().set(http::known_header::allow, "GET, HEAD");
      co_await ctx.reply(http::status::method_not_allowed);
      co_return;
    }

    std::string_view rel_raw;
    if (!ctx.params().empty()) {
      rel_raw = ctx.params().begin()->value;
    }

    if (rel_raw.find('\0') != std::string_view::npos || rel_raw.find('\\') != std::string_view::npos) {
      throw bad_request_error("invalid characters in file path");
    }

    while (!rel_raw.empty() && rel_raw.front() == '/') {
      rel_raw.remove_prefix(1);
    }

    std::filesystem::path rel_path(rel_raw);
    if (!cfg.allow_hidden && has_hidden_component(rel_path)) {
      co_await ctx.reply(http::status::not_found);
      co_return;
    }

    auto target_opt = resolve_safe_path(root, root / rel_path);
    if (!target_opt) {
      co_await ctx.reply(http::status::not_found);
      co_return;
    }
    auto target = std::move(*target_opt);

    std::error_code fs_ec;
    if (std::filesystem::is_directory(target, fs_ec)) {
      if (cfg.index_file.empty()) {
        co_await ctx.reply(http::status::not_found);
        co_return;
      }

      if (cfg.redirect_trailing_slash && !ctx.path().ends_with('/')) {
        std::string location(ctx.path());
        location.push_back('/');
        ctx.response_headers().set(http::known_header::location, location);
        co_await ctx.reply(http::status::moved_permanently);
        co_return;
      }

      target = target / cfg.index_file;
    }

    if (!std::filesystem::is_regular_file(target, fs_ec)) {
      co_await ctx.reply(http::status::not_found);
      co_return;
    }

    const auto file_size = std::filesystem::file_size(target, fs_ec);
    const auto lw_time = std::filesystem::last_write_time(target, fs_ec);
    if (fs_ec) {
      co_await ctx.reply(http::status::not_found);
      co_return;
    }

    if (cfg.enable_etag) {
      const auto ticks = lw_time.time_since_epoch().count();
      const std::string etag = std::format("W/\"{:x}-{:x}\"", file_size, ticks);
      ctx.response_headers().set(http::known_header::etag, etag);

      if (auto inm = ctx.request_headers().value(http::known_header::if_none_match)) {
        if (*inm == etag) {
          co_await ctx.reply(http::status::not_modified);
          co_return;
        }
      }
    }

    if (!cfg.cache_control.empty()) {
      ctx.response_headers().set(http::known_header::cache_control, cfg.cache_control);
    }

    ctx.response_headers().set(http::known_header::content_type, detect_mime_type(target));
    ctx.response_headers().set(http::known_header::content_length, std::to_string(file_size));

    if (ctx.method() == http::method::head) {
      co_await ctx.reply(http::status::ok);
      co_return;
    }

    auto file = co_await io::file_stream::open(target, std::ios::in);
    co_await ctx.reply(http::status::ok, file);
  };

  return handler;
}


} // namespace conserv::http::server