module conserv.http.server;

import std;
import conserv;
import conserv.io;
import conserv.http;
import :request_context;


namespace conserv::http::server {
namespace {


std::optional<http::method> parse_method(std::string_view str) noexcept {
  switch (str.size()) {
    case 3:
      if (str == "GET") return http::method::get;
      if (str == "PUT") return http::method::put;
      break;
    case 4:
      if (str == "HEAD") return http::method::head;
      if (str == "POST") return http::method::post;
      break;
    case 5:
      if (str == "TRACE") return http::method::trace;
      if (str == "PATCH") return http::method::patch;
      break;
    case 6:
      if (str == "DELETE") return http::method::delete_;
      break;
    case 7:
      if (str == "CONNECT") return http::method::connect;
      if (str == "OPTIONS") return http::method::options;
      break;
    default:
      break;
  }
  return std::nullopt;
}


std::optional<http::version> parse_version(std::string_view str) noexcept {
  if (str == "HTTP/1.1") return http::version::http_1_1;
  if (str == "HTTP/1.0") return http::version::http_1_0;
  return std::nullopt;
}


constexpr std::string_view reason_phrase(http::status s) noexcept {
  using http::status;
  switch (s) {
    case status::continue_:           return "Continue";
    case status::switching_protocols: return "Switching Protocols";
    case status::ok:                  return "OK";
    case status::created:             return "Created";
    case status::accepted:            return "Accepted";
    case status::no_content:          return "No Content";
    case status::partial_content:     return "Partial Content";
    case status::moved_permanently:   return "Moved Permanently";
    case status::found:               return "Found";
    case status::see_other:           return "See Other";
    case status::not_modified:        return "Not Modified";
    case status::temporary_redirect:  return "Temporary Redirect";
    case status::permanent_redirect:  return "Permanent Redirect";
    case status::bad_request:         return "Bad Request";
    case status::unauthorized:        return "Unauthorized";
    case status::forbidden:           return "Forbidden";
    case status::not_found:           return "Not Found";
    case status::method_not_allowed:  return "Method Not Allowed";
    case status::request_timeout:     return "Request Timeout";
    case status::conflict:            return "Conflict";
    case status::gone:                return "Gone";
    case status::length_required:     return "Length Required";
    case status::payload_too_large:   return "Content Too Large";
    case status::uri_too_long:        return "URI Too Long";
    case status::unsupported_media:   return "Unsupported Media Type";
    case status::too_many_requests:   return "Too Many Requests";
    case status::internal_error:      return "Internal Server Error";
    case status::not_implemented:     return "Not Implemented";
    case status::bad_gateway:         return "Bad Gateway";
    case status::service_unavailable: return "Service Unavailable";
    case status::gateway_timeout:     return "Gateway Timeout";
  }
  return "OK";
}


constexpr bool status_forbids_body(http::status s) noexcept {
  const auto code = static_cast<std::uint16_t>(s);
  return (code >= 100 && code < 200) || s == http::status::no_content || s == http::status::not_modified;
}


} // namespace


request_context::request_context(io::rw_stream& stream, std::size_t buffer_size)
  : reader_(stream, buffer_size)
  , writer_(stream, buffer_size) {
}


http::method request_context::method() const noexcept {
  return method_;
}


http::version request_context::version() const noexcept {
  return version_;
}


std::string_view request_context::target() const noexcept {
  return target_;
}


std::string_view request_context::path() const noexcept {
  return decoded_path_;
}


const http::query_view& request_context::query() const noexcept {
  return query_;
}


const path_params& request_context::params() const noexcept {
  return path_params_;
}


const http::headers_view& request_context::request_headers() const noexcept {
  return request_headers_;
}


awaitable<io::read_stream&> request_context::request_body() {
  if (expect_continue_pending_) {
    expect_continue_pending_ = false;
    if (!replied_) {
      constexpr std::string_view continue_response = "HTTP/1.1 100 Continue\r\n\r\n";
      co_await writer_.write_all(std::as_bytes(std::span{continue_response}));
      co_await writer_.flush();
    }
  }

  co_return std::visit([](auto& s) -> io::read_stream& {
    return s;
  }, request_body_);
}


const http::headers& request_context::response_headers() const noexcept {
  return response_headers_;
}


http::headers& request_context::response_headers() noexcept {
  return response_headers_;
}


bool request_context::is_replied() const noexcept {
  return replied_;
}


http::status request_context::response_status() const noexcept {
  return response_status_;
}


awaitable<io::write_stream&> request_context::reply(http::status status) {
  if (replied_) {
    throw logic_error("reply() has already been called for this request");
  }
  replied_ = true;
  response_status_ = status;

  if (expect_continue_pending_) {
    close_connection_ = true;
  }

  const bool want_keep_alive = resolve_keep_alive();
  if (auto conn = response_headers_.field(http::known_header::connection)) {
    if (conn->contains_token("close")) {
      close_connection_ = true;
    }
  } else {
    if (want_keep_alive) {
      response_headers_.set(http::known_header::connection, "keep-alive");
    } else {
      response_headers_.set(http::known_header::connection, "close");
      close_connection_ = true;
    }
  }

  const bool no_body = status_forbids_body(status) || (method_ == http::method::head);

  if (no_body) {
    response_headers_.erase(http::known_header::transfer_encoding);
    response_body_.emplace<http::empty_write_stream>();
  } else if (auto cl_str = response_headers_.value(http::known_header::content_length)) {
    std::uint64_t cl = 0;
    const auto* end = cl_str->data() + cl_str->size();
    auto [ptr, ec] = std::from_chars(cl_str->data(), end, cl);
    if (ec != std::errc{} || ptr != end) {
      throw invalid_argument("invalid Content-Length header in response");
    }
    response_body_.emplace<http::fixed_write_stream>(writer_, cl);
  } else if (version_ == http::version::http_1_1) {
    response_headers_.set(http::known_header::transfer_encoding, "chunked");
    response_body_.emplace<http::chunked_write_stream>(writer_);
  } else {
    close_connection_ = true;
    response_body_.emplace<http::fixed_write_stream>(writer_, std::numeric_limits<std::uint64_t>::max());
  }

  response_head_buffer_.clear();
  response_head_buffer_.reserve(512);

  std::format_to(
    std::back_inserter(response_head_buffer_),
    "{} {} {}\r\n",
    version_,
    static_cast<std::uint16_t>(status),
    reason_phrase(status)
  );

  for (const auto& field : response_headers_.fields()) {
    std::format_to(std::back_inserter(response_head_buffer_), "{}: {}\r\n", field.name(), field.value());
  }
  response_head_buffer_.append("\r\n");

  co_await writer_.write_all(std::as_bytes(std::span{response_head_buffer_}));

  co_return std::visit([](auto& s) -> io::write_stream& {
    return s;
  }, response_body_);
}


awaitable<void> request_context::reply(http::status status, io::read_stream& body) {
  auto& out = co_await reply(status);
  if (method_ == http::method::head || status_forbids_body(status)) {
    co_return;
  }
  co_await io::copy(body, out);
}


awaitable<void> request_context::reply(http::status status, std::span<const std::byte> body) {
  if (!body.empty() && !status_forbids_body(status)) {
    response_headers_.set(http::known_header::content_length, std::to_string(body.size()));
  }

  auto& out = co_await reply(status);
  if (!body.empty() && method_ != http::method::head && !status_forbids_body(status)) {
    co_await out.write_all(body);
  }
}


awaitable<void> request_context::reply(http::status status, std::string_view body) {
  co_await reply(status, std::as_bytes(std::span{body.data(), body.size()}));
}


void request_context::reset_state() noexcept {
  method_ = http::method::get;
  version_ = http::version::http_1_1;
  query_ = {};
  target_.clear();
  decoded_path_.clear();
  path_params_.clear();
  request_headers_buffer_.clear();
  request_headers_ = {};
  request_body_.emplace<http::empty_read_stream>();

  response_status_ = http::status::ok;
  response_headers_.clear();
  response_body_.emplace<http::empty_write_stream>();
  response_head_buffer_.clear();

  replied_ = false;
  close_connection_ = false;
  expect_continue_pending_ = false;
}


awaitable<bool> request_context::read_next_request(std::size_t max_header_size) {
  reset_state();

  if (reader_.available() == 0) {
    if (co_await reader_.fill() == 0) {
      co_return false;
    }
  }

  std::string_view raw_head = co_await reader_.read_until("\r\n\r\n", max_header_size);
  if (raw_head.empty()) {
    if (reader_.available() == 0) {
      co_return false;
    }
    throw bad_request_error("unexpected EOF while reading HTTP request headers");
  }

  const auto first_crlf = raw_head.find("\r\n");
  if (first_crlf == std::string_view::npos) {
    throw bad_request_error("malformed HTTP request line");
  }

  const std::string_view first_line = raw_head.substr(0, first_crlf);
  if (!parse_first_line(first_line)) {
    throw bad_request_error("invalid HTTP request line or URI encoding");
  }

  request_headers_buffer_ = raw_head.substr(first_crlf + 2);
  auto parsed_headers = http::headers_view::parse(std::as_bytes(std::span{request_headers_buffer_}));
  if (!parsed_headers) {
    throw bad_request_error("invalid HTTP headers syntax");
  }
  request_headers_ = *parsed_headers;

  if (version_ == http::version::http_1_1 && !request_headers_.value(http::known_header::host).has_value()) {
    throw bad_request_error("missing Host header in HTTP/1.1 request");
  }

  reader_.consume(raw_head.size());

  if (!setup_request_body()) {
    throw bad_request_error("invalid Content-Length or Transfer-Encoding in request");
  }

  co_return true;
}


awaitable<bool> request_context::finish_transaction(std::size_t max_drain_bytes) {
  if (!replied_) {
    co_await reply(http::status::no_content);
  }

  if (auto* chunked = std::get_if<http::chunked_write_stream>(&response_body_)) {
    co_await chunked->finish();
  } else if (auto* fixed = std::get_if<http::fixed_write_stream>(&response_body_)) {
    if (!fixed->is_complete()) {
      close_connection_ = true;
    }
  }

  co_await writer_.flush();

  if (close_connection_ || !resolve_keep_alive()) {
    co_return false;
  }

  // Если клиент ждал 100 Continue, но обработчик ответил без чтения тела (например, 401/413),
  // тело не было отправлено клиентом — закрываем соединение вместо drain_request_body().
  if (expect_continue_pending_) {
    co_return false;
  }

  co_return co_await drain_request_body(max_drain_bytes);
}


awaitable<bool> request_context::drain_request_body(std::size_t max_drain_bytes) {
  const bool already_eof = std::visit([](const auto& s) {
    return s.eof();
  }, request_body_);

  if (already_eof) {
    co_return true;
  }

  auto& stream = co_await request_body();
  std::array<std::byte, 4096> scratch{};
  std::size_t drained = 0;

  while (true) {
    const std::size_t allowed = std::min(scratch.size(), max_drain_bytes - drained);
    if (allowed == 0) {
      co_return false;
    }

    const std::size_t n = co_await stream.read(std::span<std::byte>{scratch.data(), allowed});
    if (n == 0) {
      co_return true;
    }
    drained += n;
  }
}


bool request_context::parse_first_line(std::string_view line) {
  const auto sp1 = line.find(' ');
  if (sp1 == std::string_view::npos) {
    return false;
  }

  const auto sp2 = line.find(' ', sp1 + 1);
  if (sp2 == std::string_view::npos) {
    return false;
  }

  if (line.find(' ', sp2 + 1) != std::string_view::npos) {
    return false;
  }

  const auto parsed_m = parse_method(line.substr(0, sp1));
  const auto parsed_v = parse_version(line.substr(sp2 + 1));
  if (!parsed_m || !parsed_v) {
    return false;
  }

  method_ = *parsed_m;
  version_ = *parsed_v;

  const std::string_view raw_target = line.substr(sp1 + 1, sp2 - (sp1 + 1));
  if (raw_target.empty()) {
    return false;
  }
  target_ = raw_target;

  const std::string_view owned_target = target_;
  const auto q_pos = owned_target.find('?');
  const std::string_view raw_path = (q_pos == std::string_view::npos) ? owned_target : owned_target.substr(0, q_pos);
  const std::string_view raw_query = (q_pos == std::string_view::npos) ? std::string_view{} : owned_target.substr(q_pos + 1);

  if (!url::decode_to(raw_path, decoded_path_, false)) {
    return false;
  }

  query_ = http::query_view::parse(raw_query, true);
  return true;
}


bool request_context::resolve_keep_alive() const noexcept {
  if (close_connection_) {
    return false;
  }

  auto* conn = request_headers_.field(http::known_header::connection);
  if (version_ == http::version::http_1_1) {
    return !conn || !conn->contains_token("close");
  }

  return conn && conn->contains_token("keep-alive");
}


bool request_context::setup_request_body() {
  const auto* ex = request_headers_.field(http::known_header::expect);
  if (ex && !ex->contains_token("100-continue")) {
    return false;
  }

  const auto* te = request_headers_.field(http::known_header::transfer_encoding);
  const auto* cl = request_headers_.field(http::known_header::content_length);

  if (te && cl) {
    return false;
  }

  if (te) {
    if (!te->contains_token("chunked")) {
      return false;
    }
    request_body_.emplace<http::chunked_read_stream>(reader_);
  } else if (cl) {
    const auto all_cl = request_headers_.fields(http::known_header::content_length);
    if (all_cl.size() > 1) {
      return false;
    }

    std::uint64_t length = 0;
    const auto* end = cl->value().data() + cl->value().size();
    auto [ptr, ec] = std::from_chars(cl->value().data(), end, length);
    if (ec != std::errc{} || ptr != end) {
      return false;
    }

    if (length == 0) {
      request_body_.emplace<http::empty_read_stream>();
    } else {
      request_body_.emplace<http::fixed_read_stream>(reader_, length);
    }
  } else {
    request_body_.emplace<http::empty_read_stream>();
  }

  if (ex && version_ == http::version::http_1_1 && !std::holds_alternative<http::empty_read_stream>(request_body_)) {
    expect_continue_pending_ = true;
  }

  return true;
}


} // namespace conserv::http::server
