module conserv.http;

import std;
import :headers;


namespace conserv::http {
namespace {


constexpr std::array<std::string_view, static_cast<std::size_t>(known_header::count_)> known_names = {{
  "Accept",
  "Accept-Charset",
  "Accept-Encoding",
  "Accept-Language",
  "Accept-Ranges",
  "Age",
  "Allow",
  "Authorization",
  "Cache-Control",
  "Connection",
  "Content-Disposition",
  "Content-Encoding",
  "Content-Language",
  "Content-Length",
  "Content-Location",
  "Content-MD5",
  "Content-Range",
  "Content-Type",
  "Cookie",
  "Date",
  "ETag",
  "Expect",
  "Expires",
  "From",
  "Host",
  "If-None-Match",
  "Last-Modified",
  "Location",
  "Pragma",
  "Range",
  "Retry-After",
  "Server",
  "Set-Cookie",
  "Transfer-Encoding",
  "User-Agent",
  "WWW-Authenticate"
}};


constexpr unsigned char ascii_tolower(unsigned char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
}


struct iless {
  constexpr bool operator()(std::string_view a, std::string_view b) const noexcept {
    if (a.size() != b.size()) {
      return a.size() < b.size();
    }

    for (std::size_t i = 0; i < a.size(); ++i) {
      const auto c1 = ascii_tolower(static_cast<unsigned char>(a[i]));
      const auto c2 = ascii_tolower(static_cast<unsigned char>(b[i]));
      if (c1 != c2) {
        return c1 < c2;
      }
    }

    return false;
  }
};


constexpr bool iequals(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) {
    return false;
  }

  return std::ranges::equal(a, b, [](unsigned char c1, unsigned char c2) noexcept {
    return ascii_tolower(c1) == ascii_tolower(c2);
  });
}


constexpr std::string_view known_name(known_header header) noexcept {
  const auto idx = static_cast<std::size_t>(header);
  return idx < known_names.size() ? known_names[idx] : std::string_view{};
}


constexpr std::optional<known_header> parse_known(std::string_view name) noexcept {
  for (std::size_t i = 0; i < known_names.size(); ++i) {
    if (known_names[i].size() == name.size() && iequals(known_names[i], name)) {
      return static_cast<known_header>(i);
    }
  }
  return std::nullopt;
}


// Обрезка OWS (пробелов и табуляций) по RFC 9110
constexpr std::string_view trim_ows(std::string_view sv) noexcept {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) {
    sv.remove_suffix(1);
  }
  return sv;
}


// Проекция для передачи header_field в iless
constexpr std::string_view field_name_proj(const header_field& f) noexcept {
  return f.name();
}


} // namespace


header_field::header_field(std::string_view name, std::string_view value) noexcept
  : known_(parse_known(name))
  , name_(name)
  , value_(value) {
}


header_field::header_field(known_header known, std::string_view value) noexcept
  : known_(known)
  , name_(known_name(known))
  , value_(value) {
}


std::optional<known_header> header_field::known() const noexcept {
  return known_;
}


std::string_view header_field::name() const noexcept {
  return owned_name_.empty() ? name_ : owned_name_;
}


std::string_view header_field::value() const noexcept {
  return owned_value_.empty() ? value_ : owned_value_;
}


bool header_field::contains_token(std::string_view token) const noexcept {
  if (token.empty()) {
    return false;
  }

  for (auto part : value() | std::views::split(',')) {
    const auto item = trim_ows(std::string_view{part});
    if (!item.empty() && iequals(item, token)) {
      return true;
    }
  }

  return false;
}


header_field header_field::to_owned() const & {
  header_field owned;
  owned.known_ = known_;
  if (known_) {
    owned.name_ = known_name(*known_);
  } else {
    owned.owned_name_ = std::string(name());
  }
  owned.owned_value_ = std::string(value());
  return owned;
}


header_field header_field::to_owned() && {
  header_field owned;
  owned.known_ = known_;
  if (known_) {
    owned.name_ = known_name(*known_);
  } else {
    owned.owned_name_ = owned_name_.empty() ? std::string(name_) : std::move(owned_name_);
  }
  owned.owned_value_ = owned_value_.empty() ? std::string(value_) : std::move(owned_value_);
  return owned;
}


std::optional<headers_view> headers_view::parse(std::span<const std::byte> buffer) {
  std::string_view raw_headers{
    reinterpret_cast<const char*>(buffer.data()),
    buffer.size()
  };

  headers_view result;
  result.fields_.reserve(16);

  while (!raw_headers.empty()) {
    const auto line_end = raw_headers.find("\r\n");
    const auto line = (line_end == std::string_view::npos) ? raw_headers : raw_headers.substr(0, line_end);

    if (line_end == std::string_view::npos) {
      raw_headers = {};
    } else {
      raw_headers.remove_prefix(line_end + 2);
    }

    // Пустая строка означает конец секции заголовков
    if (line.empty()) {
      break;
    }

    const auto colon_pos = line.find(':');
    if (colon_pos == std::string_view::npos || colon_pos == 0) {
      return std::nullopt; // Некорректный HTTP-заголовок
    }

    const auto name  = line.substr(0, colon_pos);
    const auto value = trim_ows(line.substr(colon_pos + 1));

    // По RFC 9110 между именем заголовка и ':' не допускаются пробелы
    if (name.back() == ' ' || name.back() == '\t') {
      return std::nullopt;
    }

    result.fields_.emplace_back(name, value);
  }

  std::ranges::sort(result.fields_, iless{}, field_name_proj);

  return result;
}


std::span<const header_field> headers_view::fields() const noexcept {
  return fields_;
}


std::span<const header_field> headers_view::fields(known_header known) const noexcept {
  return fields(known_name(known));
}


std::span<const header_field> headers_view::fields(std::string_view name) const noexcept {
  const auto range = std::ranges::equal_range(fields_, name, iless{}, field_name_proj);
  return std::span<const header_field>{range.begin(), range.end()};
}


const header_field* headers_view::field(known_header known) const noexcept {
  return field(known_name(known));
}


const header_field* headers_view::field(std::string_view name) const noexcept {
  auto found = fields(name);
  return found.empty() ? nullptr : &found.front();
}


std::optional<std::string_view> headers_view::value(known_header known) const noexcept {
  return value(known_name(known));
}


std::optional<std::string_view> headers_view::value(std::string_view name) const noexcept {
  const auto it = std::ranges::lower_bound(fields_, name, iless{}, field_name_proj);
  if (it != fields_.end() && iequals(it->name(), name)) {
    return it->value();
  }
  return std::nullopt;
}


headers::headers(std::initializer_list<std::pair<std::string_view, std::string_view>> init) {
  owned_fields_.reserve(init.size());
  for (const auto& [k, v] : init) {
    append(k, v);
  }
}


headers::headers(const headers_view& view) {
  const auto src = view.fields();
  owned_fields_.reserve(src.size());
  // view уже отсортирован по iless.
  for (const auto& f : src) {
    owned_fields_.push_back(f.to_owned());
  }
}


std::span<const header_field> headers::fields() const noexcept {
  return owned_fields_;
}


std::span<const header_field> headers::fields(known_header known) const noexcept {
  return fields(known_name(known));
}


std::span<const header_field> headers::fields(std::string_view name) const noexcept {
  const auto range = std::ranges::equal_range(owned_fields_, name, iless{}, field_name_proj);
  return std::span<const header_field>{range.begin(), range.end()};
}


const header_field* headers::field(known_header known) const noexcept {
  return field(known_name(known));
}


const header_field* headers::field(std::string_view name) const noexcept {
  auto found = fields(name);
  return found.empty() ? nullptr : &found.front();
}



std::optional<std::string_view> headers::value(known_header known) const noexcept {
  return value(known_name(known));
}


std::optional<std::string_view> headers::value(std::string_view name) const noexcept {
  const auto it = std::ranges::lower_bound(owned_fields_, name, iless{}, field_name_proj);
  if (it != owned_fields_.end() && iequals(it->name(), name)) {
    return it->value();
  }
  return std::nullopt;
}


headers& headers::set(known_header known, std::string_view value) {
  const auto canonical = known_name(known);
  const auto range = std::ranges::equal_range(owned_fields_, canonical, iless{}, field_name_proj);

  if (range.empty()) {
    owned_fields_.insert(range.begin(), header_field(known, value).to_owned());
    return *this;
  }

  // Заменяем первое вхождение новым значением, удаляем дубликаты
  *range.begin() = header_field(known, value).to_owned();
  if (range.size() > 1) {
    owned_fields_.erase(range.begin() + 1, range.end());
  }

  return *this;
}


headers& headers::set(std::string_view name, std::string_view value) {
  if (const auto kh = parse_known(name)) {
    set(*kh, value);
    return *this;
  }

  const auto range = std::ranges::equal_range(owned_fields_, name, iless{}, field_name_proj);
  if (range.empty()) {
    owned_fields_.insert(range.begin(), header_field(name, value).to_owned());
    return *this;
  }
  
  *range.begin() = header_field(name, value).to_owned();
  if (range.size() > 1) {
    owned_fields_.erase(range.begin() + 1, range.end());
  }

  return *this;
}


headers& headers::append(known_header known, std::string_view value) {
  const auto canonical = known_name(known);
  const auto pos = std::ranges::upper_bound(owned_fields_, canonical, iless{}, field_name_proj);
  owned_fields_.insert(pos, header_field(known, value).to_owned());
  return *this;
}


headers& headers::append(std::string_view name, std::string_view value) {
  if (const auto kh = parse_known(name)) {
    append(*kh, value);
    return *this;
  }
  const auto pos = std::ranges::upper_bound(owned_fields_, name, iless{}, field_name_proj);
  owned_fields_.emplace(pos, header_field(name, value).to_owned());
  return *this;
}


headers& headers::erase(known_header known) {
  return erase(known_name(known));
}


headers& headers::erase(std::string_view name) {
  const auto range = std::ranges::equal_range(owned_fields_, name, iless{}, field_name_proj);
  if (!range.empty()) {
    owned_fields_.erase(range.begin(), range.end());
  }
  return *this;
}


headers& headers::clear() noexcept {
  owned_fields_.clear();
  return *this;
}


} // namespace conserv::http