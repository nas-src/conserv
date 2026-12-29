module conserv.http;

import std;
import conserv;
import :url;


namespace conserv::http {
namespace {


constexpr char hex_digits[] = "0123456789ABCDEF";


constexpr bool is_unreserved_uri_char(unsigned char c) noexcept {
  return (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') ||
         c == '-' || c == '_' || c == '.' || c == '~';
}


constexpr int hex_char_to_int(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}


bool is_valid_scheme(std::string_view s) noexcept {
  if (s.empty()) {
    return false;
  }

  const unsigned char first = static_cast<unsigned char>(s.front());
  if (!std::isalpha(first)) {
    return false;
  }

  for (char ch : s.substr(1)) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (!std::isalnum(c) && ch != '+' && ch != '-' && ch != '.') {
      return false;
    }
  }

  return true;
}


std::uint16_t parse_port(std::string_view port_str) {
  if (port_str.empty()) {
    throw invalid_argument("empty port in URL");
  }

  std::uint16_t port = 0;
  const auto* end = port_str.data() + port_str.size();
  auto [ptr, ec] = std::from_chars(port_str.data(), end, port);
  if (ec != std::errc{} || ptr != end || port == 0) {
    throw invalid_argument("invalid port number in URL");
  }

  return port;
}


void parse_authority(
  std::string_view authority,
  std::string_view& out_userinfo,
  std::string_view& out_host,
  std::optional<std::uint16_t>& out_port
) {
  if (authority.empty()) {
    throw invalid_argument("empty authority in URL");
  }

  // 1. Отделяем userinfo@
  if (const auto at_pos = authority.find('@'); at_pos != std::string_view::npos) {
    out_userinfo = authority.substr(0, at_pos);
    authority = authority.substr(at_pos + 1);
    if (authority.empty()) {
      throw invalid_argument("empty host after '@' in URL");
    }
  }

  // 2. Разбираем IPv6-литерал [::1]:8080 или обычный host:port
  if (authority.front() == '[') {
    const auto close_bracket = authority.find(']');
    if (close_bracket == std::string_view::npos) {
      throw invalid_argument("unclosed IPv6 bracket in URL host");
    }

    out_host = authority.substr(1, close_bracket - 1);
    if (out_host.empty()) {
      throw invalid_argument("empty IPv6 host in URL");
    }

    const auto rest = authority.substr(close_bracket + 1);
    if (!rest.empty()) {
      if (rest.front() != ':') {
        throw invalid_argument("unexpected characters after IPv6 host in URL");
      }
      out_port = parse_port(rest.substr(1));
    }
  } else {
    const auto colon_pos = authority.find(':');
    if (colon_pos == std::string_view::npos) {
      out_host = authority;
    } else {
      out_host = authority.substr(0, colon_pos);
      out_port = parse_port(authority.substr(colon_pos + 1));
    }

    if (out_host.empty()) {
      throw invalid_argument("empty host in URL");
    }
  }
}


void append_query_string(std::string& out, const query& q) {
  const auto all = q.params();
  if (all.empty()) {
    return;
  }

  out.push_back('?');
  bool first = true;
  for (const auto& p : all) {
    if (!first) {
      out.push_back('&');
    }
    first = false;
    out.append(p.name());
    if (!p.value().empty()) {
      out.push_back('=');
      out.append(p.value());
    }
  }
}


} // namespace


url_view url_view::parse(std::string_view raw_url) {
  if (raw_url.empty()) {
    throw invalid_argument("URL cannot be empty");
  }

  url_view result;
  std::string_view rest = raw_url;

  // 1. Отделяем #fragment
  if (const auto hash_pos = rest.find('#'); hash_pos != std::string_view::npos) {
    result.fragment_ = rest.substr(hash_pos + 1);
    rest = rest.substr(0, hash_pos);
  }

  // 2. Отделяем ?query
  if (const auto q_pos = rest.find('?'); q_pos != std::string_view::npos) {
    result.query_ = query_view::parse(rest.substr(q_pos + 1));
    rest = rest.substr(0, q_pos);
  }

  // 3. Проверяем наличие scheme://
  if (const auto scheme_sep = rest.find("://"); scheme_sep != std::string_view::npos) {
    const auto scheme_part = rest.substr(0, scheme_sep);
    if (!is_valid_scheme(scheme_part)) {
      throw invalid_argument("invalid scheme in URL");
    }
    result.scheme_ = scheme_part;
    rest = rest.substr(scheme_sep + 3);

    // Выделяем authority до первого '/' (или до конца строки)
    const auto path_pos = rest.find('/');
    const auto authority = (path_pos == std::string_view::npos) ? rest : rest.substr(0, path_pos);
    parse_authority(authority, result.userinfo_, result.host_, result.port_);

    result.path_ = (path_pos == std::string_view::npos) ? std::string_view{} : rest.substr(path_pos);
  } else {
    // Относительный URL / HTTP request-target (например, "/api/v1/users")
    result.path_ = rest;
  }

  return result;
}


std::string_view url_view::scheme() const noexcept {
  return scheme_;
}


std::string_view url_view::userinfo() const noexcept {
  return userinfo_;
}


std::string_view url_view::host() const noexcept {
  return host_;
}


std::optional<std::uint16_t> url_view::port() const noexcept {
  return port_;
}


std::string_view url_view::path() const noexcept {
  return path_;
}


const query_view& url_view::query() const noexcept {
  return query_;
}


std::string_view url_view::fragment() const noexcept {
  return fragment_;
}


bool url_view::is_relative() const noexcept {
  return scheme_.empty();
}


std::string url::encode(std::string_view input, bool space_as_plus) {
  std::string out;
  out.reserve(input.size());

  for (char ch : input) {
    const auto c = static_cast<unsigned char>(ch);
    if (is_unreserved_uri_char(c)) {
      out.push_back(static_cast<char>(c));
    } else if (space_as_plus && c == ' ') {
      out.push_back('+');
    } else {
      out.push_back('%');
      out.push_back(hex_digits[(c >> 4) & 0x0F]);
      out.push_back(hex_digits[c & 0x0F]);
    }
  }

  return out;
}


std::optional<std::string> url::decode(std::string_view encoded, bool plus_as_space) {
  std::string out;
  out.reserve(encoded.size());
  if (!decode_to(encoded, out, plus_as_space)) {
    return std::nullopt;
  }
  return out;
}


bool url::decode_to(std::string_view encoded, std::string& out, bool plus_as_space) {
  for (std::size_t i = 0; i < encoded.size(); ++i) {
    const char c = encoded[i];
    if (c == '%') {
      if (i + 2 >= encoded.size()) {
        return false;
      }
      const int hi = hex_char_to_int(encoded[i + 1]);
      const int lo = hex_char_to_int(encoded[i + 2]);
      if (hi < 0 || lo < 0) {
        return false;
      }
      out.push_back(static_cast<char>((hi << 4) | lo));
      i += 2;
    } else if (plus_as_space && c == '+') {
      out.push_back(' ');
    } else {
      out.push_back(c);
    }
  }
  return true;
}


bool url::needs_decode(std::string_view str, bool plus_as_space) noexcept {
  return plus_as_space ?
        (str.find_first_of("%+") != std::string_view::npos) :
        (str.find('%') != std::string_view::npos);
}


url::url(const url_view& view)
  : scheme_(view.scheme())
  , userinfo_(view.userinfo())
  , host_(view.host())
  , port_(view.port())
  , path_(view.path())
  , query_(view.query())
  , fragment_(view.fragment()) {
}


url::url(std::string_view raw_url)
  : url(url_view::parse(raw_url)) {
}


std::string_view url::scheme() const noexcept {
  return scheme_;
}


std::string_view url::userinfo() const noexcept {
  return userinfo_;
}


std::string_view url::host() const noexcept {
  return host_;
}


std::optional<std::uint16_t> url::port() const noexcept {
  return port_;
}


std::optional<std::uint16_t> url::effective_port() const noexcept {
  if (port_.has_value()) {
    return port_;
  }
  if (scheme_ == "http" || scheme_ == "ws") {
    return 80;
  }
  if (scheme_ == "https" || scheme_ == "wss") {
    return 443;
  }
  return std::nullopt;
}


std::string_view url::path() const noexcept {
  return path_;
}


const http::query& url::query() const noexcept {
  return query_;
}


http::query& url::query() noexcept {
  return query_;
}


std::string_view url::fragment() const noexcept {
  return fragment_;
}


url& url::set_scheme(std::string_view scheme) {
  if (!scheme.empty() && !is_valid_scheme(scheme)) {
    throw invalid_argument("invalid scheme in URL");
  }
  scheme_ = scheme;
  return *this;
}


url& url::set_userinfo(std::string_view userinfo) {
  userinfo_ = userinfo;
  return *this;
}


url& url::set_host(std::string_view host) {
  host_ = host;
  return *this;
}


url& url::set_port(std::optional<std::uint16_t> port) noexcept {
  port_ = port;
  return *this;
}


url& url::set_path(std::string_view path) {
  path_ = path;
  return *this;
}


url& url::set_fragment(std::string_view fragment) {
  fragment_ = fragment;
  return *this;
}


std::string url::to_string() const {
  std::string out;
  out.reserve(scheme_.size() + userinfo_.size() + host_.size() + path_.size() + fragment_.size() + 32);

  if (!scheme_.empty()) {
    out.append(scheme_);
    out.append("://");
  }

  if (!host_.empty()) {
    if (!userinfo_.empty()) {
      out.append(userinfo_);
      out.push_back('@');
    }

    const bool is_ipv6 = host_.find(':') != std::string_view::npos;
    if (is_ipv6) {
      out.push_back('[');
      out.append(host_);
      out.push_back(']');
    } else {
      out.append(host_);
    }

    if (port_.has_value()) {
      out.push_back(':');
      out.append(std::to_string(*port_));
    }
  }

  if (!path_.empty()) {
    if (!host_.empty() && path_.front() != '/') {
      out.push_back('/');
    }
    out.append(path_);
  }

  append_query_string(out, query_);

  if (!fragment_.empty()) {
    out.push_back('#');
    out.append(fragment_);
  }

  return out;
}


std::string url::request_target() const {
  std::string out;
  out.reserve(path_.size() + 32);

  if (path_.empty()) {
    out.push_back('/');
  } else {
    if (path_.front() != '/') {
      out.push_back('/');
    }
    out.append(path_);
  }

  append_query_string(out, query_);
  return out;
}


} // namespace conserv::http
