module conserv.http.server;

import std;
import conserv;
import conserv.io;
import conserv.http;
import :sse;
import :request_context;


namespace conserv::http::server {


awaitable<sse_writer> sse_writer::open(request_context& ctx) {
  ctx.response_headers().set(http::known_header::content_type, "text/event-stream");
  ctx.response_headers().set(http::known_header::cache_control, "no-cache");
  ctx.response_headers().set("X-Accel-Buffering", "no");

  auto& out = co_await ctx.reply(http::status::ok);
  co_await out.flush();
  co_return sse_writer{out};
}


awaitable<void> sse_writer::stream(request_context& ctx, generator<sse_event> events) {
  auto sse = co_await open(ctx);
  if (ctx.method() == http::method::head) {
    co_return;
  }

  while (auto ev = co_await events.next()) {
    co_await sse.send(*ev);
  }
}


sse_writer::sse_writer(io::write_stream& body_out) noexcept
  : body_out_(&body_out) {
}


sse_writer::sse_writer(sse_writer&& rhs) noexcept
  : body_out_(std::exchange(rhs.body_out_, nullptr))
  , buf_(std::move(rhs.buf_)) {
}


sse_writer& sse_writer::operator=(sse_writer&& rhs) noexcept {
  if (this != &rhs) {
    body_out_ = std::exchange(rhs.body_out_, nullptr);
    buf_ = std::move(rhs.buf_);
  }
  return *this;
}


awaitable<void> sse_writer::send(const sse_event& ev) {
  if (body_out_ == nullptr) {
    throw logic_error("sse_writer is moved-from");
  }
  format_sse_fields(ev.data, ev.event, ev.id, ev.retry);
  co_await body_out_->write_all(std::as_bytes(std::span{buf_}));
  co_await body_out_->flush();
}


awaitable<void> sse_writer::send(std::string_view data, std::string_view event, std::string_view id) {
  if (body_out_ == nullptr) {
    throw logic_error("sse_writer is moved-from");
  }
  format_sse_fields(data, event, id, std::nullopt);
  co_await body_out_->write_all(std::as_bytes(std::span{buf_}));
  co_await body_out_->flush();
}


awaitable<void> sse_writer::comment(std::string_view text) {
  if (body_out_ == nullptr) {
    throw logic_error("sse_writer is moved-from");
  }
  buf_.clear();
  buf_.append(": ");
  buf_.append(text);
  buf_.append("\n\n");

  co_await body_out_->write_all(std::as_bytes(std::span{buf_}));
  co_await body_out_->flush();
}


void sse_writer::format_sse_fields(
  std::string_view data,
  std::string_view event,
  std::string_view id,
  std::optional<std::chrono::milliseconds> retry
) {
  buf_.clear();

  if (!id.empty()) {
    buf_.append("id: ");
    buf_.append(id);
    buf_.push_back('\n');
  }

  if (!event.empty()) {
    buf_.append("event: ");
    buf_.append(event);
    buf_.push_back('\n');
  }

  if (retry.has_value()) {
    std::format_to(std::back_inserter(buf_), "retry: {}\n", retry->count());
  }

  if (data.empty()) {
    buf_.append("data:\n");
  } else {
    std::string_view rem = data;
    while (true) {
      const auto nl = rem.find('\n');
      std::string_view line = (nl == std::string_view::npos) ? rem : rem.substr(0, nl);
      if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
      }
      buf_.append("data: ");
      buf_.append(line);
      buf_.push_back('\n');

      if (nl == std::string_view::npos) {
        break;
      }

      rem.remove_prefix(nl + 1);
    }
  }

  buf_.push_back('\n');
}


} // namespace conserv::http::server
