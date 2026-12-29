module conserv.schema;

import std;
import conserv;
import conserv.io;
import :error;
import :mapping;
import :json;


namespace conserv::schema::json {
namespace {


void append_utf8(std::string& out, std::uint32_t cp) {
  if (cp <= 0x7Fu) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFu) {
    out.push_back(static_cast<char>(0xC0u | ((cp >> 6) & 0x1Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else if (cp <= 0xFFFFu) {
    out.push_back(static_cast<char>(0xE0u | ((cp >> 12) & 0x0Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  } else {
    out.push_back(static_cast<char>(0xF0u | ((cp >> 18) & 0x07u)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
    out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
  }
}


} // namespace


writer::writer(std::string& dst, encode_options opts) noexcept
  : str_dst_(&dst)
  , opts_(opts) {
}


writer::writer(io::write_stream& dst, encode_options opts) noexcept
  : stream_dst_(&dst)
  , opts_(opts) {
  chunk_buf_.reserve(k_chunk_size + 256);
}


void writer::write_indent(std::size_t depth) {
  auto& out = active_buffer();
  out.push_back('\n');
  out.append(depth * opts_.indent_size, ' ');
}


void writer::before_value() {
  if (stack_.empty()) {
    return;
  }

  auto& top = stack_.back();
  if (top.kind == scope_kind::object) {
    if (!expecting_value_after_key_) {
      throw schema_error("json::writer: expected write_key() before value inside object");
    }
    expecting_value_after_key_ = false;
    return;
  }

  auto& out = active_buffer();
  if (top.has_elements) {
    out.push_back(',');
  }
  top.has_elements = true;
  if (opts_.pretty) {
    write_indent(stack_.size());
  }
}


void writer::write_null() {
  before_value();
  active_buffer().append("null");
}


void writer::write_bool(bool v) {
  before_value();
  active_buffer().append(v ? "true" : "false");
}


void writer::write_int(std::int64_t v) {
  before_value();
  char tmp[32];
  auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v);
  active_buffer().append(tmp, static_cast<std::size_t>(ptr - tmp));
}


void writer::write_double(double v) {
  if (!std::isfinite(v)) {
    throw schema_error("cannot serialize non-finite floating-point value (NaN/Infinity) to JSON");
  }
  before_value();
  char tmp[64];
  auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v);
  active_buffer().append(tmp, static_cast<std::size_t>(ptr - tmp));
}


void writer::write_string(std::string_view s) {
  before_value();
  auto& out = active_buffer();
  out.push_back('"');
  for (char raw_ch : s) {
    const auto ch = static_cast<unsigned char>(raw_ch);
    switch (ch) {
      case '"':  out.append("\\\""); break;
      case '\\': out.append("\\\\"); break;
      case '\b': out.append("\\b"); break;
      case '\f': out.append("\\f"); break;
      case '\n': out.append("\\n"); break;
      case '\r': out.append("\\r"); break;
      case '\t': out.append("\\t"); break;
      default:
        if (ch < 0x20u) {
          char esc[8];
          std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned int>(ch));
          out.append(esc, 6);
        } else {
          out.push_back(static_cast<char>(ch));
        }
        break;
    }
  }
  out.push_back('"');
}


void writer::begin_array() {
  before_value();
  active_buffer().push_back('[');
  stack_.push_back(scope_state{.kind = scope_kind::array, .has_elements = false});
}


void writer::end_array() {
  if (stack_.empty() || stack_.back().kind != scope_kind::array) {
    throw schema_error("json::writer: mismatched end_array()");
  }
  const bool had_elements = stack_.back().has_elements;
  stack_.pop_back();
  if (had_elements && opts_.pretty) {
    write_indent(stack_.size());
  }
  active_buffer().push_back(']');
}


void writer::begin_object() {
  before_value();
  active_buffer().push_back('{');
  stack_.push_back(scope_state{.kind = scope_kind::object, .has_elements = false});
  expecting_value_after_key_ = false;
}


void writer::write_key(std::string_view key) {
  if (stack_.empty() || stack_.back().kind != scope_kind::object || expecting_value_after_key_) {
    throw schema_error("json::writer: unexpected write_key()");
  }

  auto& top = stack_.back();
  auto& out = active_buffer();
  if (top.has_elements) {
    out.push_back(',');
  }
  top.has_elements = true;

  if (opts_.pretty) {
    write_indent(stack_.size());
  }

  expecting_value_after_key_ = true;
  write_string(key);
  expecting_value_after_key_ = true;
  out.append(opts_.pretty ? ": " : ":");
}


void writer::end_object() {
  if (stack_.empty() || stack_.back().kind != scope_kind::object || expecting_value_after_key_) {
    throw schema_error("json::writer: mismatched end_object()");
  }
  const bool had_elements = stack_.back().has_elements;
  stack_.pop_back();
  if (had_elements && opts_.pretty) {
    write_indent(stack_.size());
  }
  active_buffer().push_back('}');
}


bool writer::needs_flush() const noexcept {
  return stream_dst_ != nullptr && chunk_buf_.size() >= k_chunk_size;
}


awaitable<void> writer::flush() {
  if (stream_dst_ != nullptr && !chunk_buf_.empty()) {
    co_await stream_dst_->write_all(std::as_bytes(std::span{chunk_buf_}));
    chunk_buf_.clear();
  }
}


reader::reader(std::string_view text) noexcept
  : mem_src_(text)
  , stream_eof_(true) {
}


reader::reader(io::read_stream& stream) noexcept
  : stream_src_(&stream)
  , stream_eof_(false) {
  buf_.reserve(k_read_chunk_size * 2);
}


bool reader::needs_refill() const noexcept {
  if (stream_src_ == nullptr || stream_eof_) {
    return false;
  }
  if ((buf_.size() - pos_) < k_refill_threshold) {
    return true;
  }

  // Проверяем, не начинается ли с текущей позиции строковый литерал, который ещё не закрыт в buf_
  std::size_t scan = pos_;
  while (scan < buf_.size() &&
         (buf_[scan] == ' ' || buf_[scan] == '\t' || buf_[scan] == '\r' ||
          buf_[scan] == '\n' || buf_[scan] == ',' || buf_[scan] == ':')) {
    ++scan;
  }

  if (scan < buf_.size() && buf_[scan] == '"') {
    ++scan;
    while (scan < buf_.size()) {
      if (buf_[scan] == '\\') {
        if (scan + 1 >= buf_.size()) {
          return true;
        }
        scan += 2;
        continue;
      }
      if (buf_[scan] == '"') {
        return false; // Строка целиком в буфере
      }
      ++scan;
    }
    return true; // Закрывающая кавычка ещё не дочитана из потока
  }

  return false;
}


awaitable<void> reader::refill() {
  if (stream_src_ == nullptr || stream_eof_) {
    co_return;
  }

  if (pos_ > 0) {
    buf_.erase(0, pos_);
    pos_ = 0;
  }

  std::array<std::byte, k_read_chunk_size> tmp{};
  while (buf_.size() < k_refill_threshold && !stream_eof_) {
    const std::size_t n = co_await stream_src_->read(tmp);
    if (n == 0) {
      stream_eof_ = true;
      break;
    }
    buf_.append(reinterpret_cast<const char*>(tmp.data()), n);
  }

  std::size_t scan = 0;
  while (scan < buf_.size() &&
         (buf_[scan] == ' ' || buf_[scan] == '\t' || buf_[scan] == '\r' ||
          buf_[scan] == '\n' || buf_[scan] == ',' || buf_[scan] == ':')) {
    ++scan;
  }

  if (scan < buf_.size() && buf_[scan] == '"') {
    ++scan;
    while (!stream_eof_) {
      bool closed = false;
      while (scan < buf_.size()) {
        if (buf_[scan] == '\\') {
          scan += 2;
          continue;
        }
        if (buf_[scan] == '"') {
          closed = true;
          break;
        }
        ++scan;
      }
      if (closed) {
        break;
      }
      const std::size_t n = co_await stream_src_->read(tmp);
      if (n == 0) {
        stream_eof_ = true;
        break;
      }
      buf_.append(reinterpret_cast<const char*>(tmp.data()), n);
    }
  }
}


char reader::peek_char() const {
  if (eof()) {
    fail("unexpected end of JSON input");
  }
  return src()[pos_];
}


char reader::advance_char() {
  const char ch = peek_char();
  ++pos_;
  if (ch == '\n') {
    ++line_;
    col_ = 1;
  } else {
    ++col_;
  }
  return ch;
}


[[noreturn]] void reader::fail(std::string_view msg) const {
  throw parse_error(line_, col_, msg);
}


void reader::skip_ws() noexcept {
  const auto s = src();
  while (pos_ < s.size()) {
    const char ch = s[pos_];
    if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      ++pos_;
      if (ch == '\n') {
        ++line_;
        col_ = 1;
      } else {
        ++col_;
      }
    } else {
      break;
    }
  }
}


void reader::consume_value_prefix() {
  if (stack_.empty()) {
    return;
  }

  auto& top = stack_.back();
  if (top.kind == container_kind::object) {
    if (top.expect_key) {
      fail("expected object key before value");
    }
    top.expect_key = true;
    return;
  }

  if (!top.first) {
    skip_ws();
    if (eof() || peek_char() != ',') {
      fail("expected ',' between JSON array elements");
    }
    advance_char();
  }
  top.first = false;
}


token_kind reader::peek() {
  skip_ws();

  if (!stack_.empty()) {
    auto& top = stack_.back();
    if (top.kind == container_kind::array) {
      if (!eof() && peek_char() == ']') {
        return token_kind::array_end;
      }
      if (!top.first) {
        if (eof() || peek_char() != ',') {
          fail("expected ',' or ']' in JSON array");
        }
        advance_char();
        top.first = true;
        skip_ws();
      }
    } else if (top.kind == container_kind::object && top.expect_key) {
      if (!eof() && peek_char() == '}') {
        return token_kind::object_end;
      }
      if (!top.first) {
        if (eof() || peek_char() != ',') {
          fail("expected ',' or '}' in JSON object");
        }
        advance_char();
        top.first = true;
        skip_ws();
      }
    }
  }

  if (eof()) {
    return token_kind::end_of_input;
  }

  const char ch = peek_char();
  switch (ch) {
    case 'n': return token_kind::null_val;
    case 't':
    case 'f': return token_kind::bool_val;
    case '"': return token_kind::string_val;
    case '[': return token_kind::array_start;
    case ']': return token_kind::array_end;
    case '{': return token_kind::object_start;
    case '}': return token_kind::object_end;
    default: {
      if (ch != '-' && (ch < '0' || ch > '9')) {
        fail(std::format("unexpected character '{}'", ch));
      }
      const auto s = src();
      for (std::size_t i = pos_; i < s.size(); ++i) {
        const char c = s[i];
        if ((c >= '0' && c <= '9') || c == '-' || c == '+') {
          continue;
        }
        if (c == '.' || c == 'e' || c == 'E') {
          return token_kind::double_val;
        }
        break;
      }
      return token_kind::int_val;
    }
  }
}


void reader::consume_null() {
  skip_ws();
  consume_value_prefix();
  skip_ws();

  if (!src().substr(pos_).starts_with("null")) {
    fail("expected 'null' literal");
  }
  for (int i = 0; i < 4; ++i) {
    advance_char();
  }
}


bool reader::read_bool() {
  skip_ws();
  consume_value_prefix();
  skip_ws();

  const auto rem = src().substr(pos_);
  if (rem.starts_with("true")) {
    for (int i = 0; i < 4; ++i) advance_char();
    return true;
  }
  if (rem.starts_with("false")) {
    for (int i = 0; i < 5; ++i) advance_char();
    return false;
  }
  fail("expected boolean literal ('true' or 'false')");
}


std::string reader::scan_number_token(bool& out_is_float) {
  std::string token;
  out_is_float = false;

  if (!eof() && peek_char() == '-') {
    token.push_back(advance_char());
  }
  if (eof() || peek_char() < '0' || peek_char() > '9') {
    fail("invalid JSON number");
  }

  if (peek_char() == '0') {
    token.push_back(advance_char());
    if (!eof() && peek_char() >= '0' && peek_char() <= '9') {
      fail("leading zeros are not allowed in JSON numbers");
    }
  } else {
    while (!eof() && peek_char() >= '0' && peek_char() <= '9') {
      token.push_back(advance_char());
    }
  }

  if (!eof() && peek_char() == '.') {
    out_is_float = true;
    token.push_back(advance_char());
    if (eof() || peek_char() < '0' || peek_char() > '9') {
      fail("expected digit after decimal point");
    }
    while (!eof() && peek_char() >= '0' && peek_char() <= '9') {
      token.push_back(advance_char());
    }
  }

  if (!eof() && (peek_char() == 'e' || peek_char() == 'E')) {
    out_is_float = true;
    token.push_back(advance_char());
    if (!eof() && (peek_char() == '+' || peek_char() == '-')) {
      token.push_back(advance_char());
    }
    if (eof() || peek_char() < '0' || peek_char() > '9') {
      fail("expected digit in exponent");
    }
    while (!eof() && peek_char() >= '0' && peek_char() <= '9') {
      token.push_back(advance_char());
    }
  }

  return token;
}


std::int64_t reader::read_int() {
  skip_ws();
  consume_value_prefix();
  skip_ws();

  bool is_float = false;
  const std::string token = scan_number_token(is_float);
  if (is_float) {
    throw type_mismatch_error(std::format("expected integer, got floating-point '{}'", token));
  }

  std::int64_t val = 0;
  auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), val);
  if (ec != std::errc{} || ptr != token.data() + token.size()) {
    fail("JSON integer out of int64 range");
  }
  return val;
}


double reader::read_double() {
  skip_ws();
  consume_value_prefix();
  skip_ws();

  bool is_float = false;
  const std::string token = scan_number_token(is_float);

  double val = 0.0;
  auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), val);
  if (ec != std::errc{} || ptr != token.data() + token.size() || !std::isfinite(val)) {
    fail("JSON floating-point number out of range");
  }
  return val;
}


std::uint16_t reader::parse_hex4() {
  std::uint16_t code = 0;
  for (int i = 0; i < 4; ++i) {
    if (eof()) {
      fail("incomplete \\uXXXX escape sequence");
    }
    const char c = advance_char();
    code <<= 4;
    if (c >= '0' && c <= '9') {
      code |= static_cast<std::uint16_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      code |= static_cast<std::uint16_t>(10 + (c - 'a'));
    } else if (c >= 'A' && c <= 'F') {
      code |= static_cast<std::uint16_t>(10 + (c - 'A'));
    } else {
      fail("invalid hex digit in \\uXXXX escape sequence");
    }
  }
  return code;
}


std::string reader::parse_string_literal() {
  if (eof() || peek_char() != '"') {
    fail("expected '\"' at start of JSON string");
  }
  advance_char();

  std::string out;
  while (!eof()) {
    const char ch = advance_char();
    if (ch == '"') {
      return out;
    }

    if (static_cast<unsigned char>(ch) < 0x20u) {
      fail("unescaped control character in JSON string");
    }

    if (ch != '\\') {
      out.push_back(ch);
      continue;
    }

    if (eof()) {
      fail("unexpected end of input after '\\'");
    }

    const char esc = advance_char();
    switch (esc) {
      case '"':  out.push_back('"'); break;
      case '\\': out.push_back('\\'); break;
      case '/':  out.push_back('/'); break;
      case 'b':  out.push_back('\b'); break;
      case 'f':  out.push_back('\f'); break;
      case 'n':  out.push_back('\n'); break;
      case 'r':  out.push_back('\r'); break;
      case 't':  out.push_back('\t'); break;
      case 'u': {
        const std::uint16_t hi = parse_hex4();
        if (hi >= 0xD800u && hi <= 0xDBFFu) {
          if (!src().substr(pos_).starts_with("\\u")) {
            fail("unpaired high UTF-16 surrogate in JSON string");
          }
          advance_char();
          advance_char();
          const std::uint16_t lo = parse_hex4();
          if (lo < 0xDC00u || lo > 0xDFFFu) {
            fail("invalid low UTF-16 surrogate in JSON string");
          }
          const std::uint32_t cp = 0x10000u +
            ((static_cast<std::uint32_t>(hi - 0xD800u) << 10) |
             static_cast<std::uint32_t>(lo - 0xDC00u));
          append_utf8(out, cp);
        } else if (hi >= 0xDC00u && hi <= 0xDFFFu) {
          fail("unexpected low UTF-16 surrogate in JSON string");
        } else {
          append_utf8(out, hi);
        }
        break;
      }
      default:
        fail(std::format("invalid escape character '\\{}'", esc));
    }
  }

  fail("unterminated JSON string literal");
}


std::string reader::read_string() {
  skip_ws();
  consume_value_prefix();
  skip_ws();
  return parse_string_literal();
}


void reader::begin_array() {
  skip_ws();
  consume_value_prefix();
  skip_ws();

  if (eof() || peek_char() != '[') {
    fail("expected '[' at start of JSON array");
  }
  advance_char();
  stack_.push_back(container_state{.kind = container_kind::array, .first = true, .expect_key = false});
}


void reader::end_array() {
  skip_ws();
  if (stack_.empty() || stack_.back().kind != container_kind::array) {
    fail("mismatched end_array()");
  }
  if (eof() || peek_char() != ']') {
    fail("expected ']' at end of JSON array");
  }
  advance_char();
  stack_.pop_back();
}


void reader::begin_object() {
  skip_ws();
  consume_value_prefix();
  skip_ws();

  if (eof() || peek_char() != '{') {
    fail("expected '{' at start of JSON object");
  }
  advance_char();
  stack_.push_back(container_state{.kind = container_kind::object, .first = true, .expect_key = true});
}


std::string reader::read_key() {
  skip_ws();
  if (stack_.empty() || stack_.back().kind != container_kind::object || !stack_.back().expect_key) {
    fail("unexpected read_key() outside object key position");
  }

  auto& top = stack_.back();
  if (!top.first) {
    if (eof() || peek_char() != ',') {
      fail("expected ',' before next key in JSON object");
    }
    advance_char();
    skip_ws();
  }
  top.first = false;

  std::string key = parse_string_literal();

  skip_ws();
  if (eof() || peek_char() != ':') {
    fail("expected ':' after key in JSON object");
  }
  advance_char();
  top.expect_key = false;

  return key;
}


void reader::end_object() {
  skip_ws();
  if (stack_.empty() || stack_.back().kind != container_kind::object || !stack_.back().expect_key) {
    fail("mismatched end_object()");
  }
  if (eof() || peek_char() != '}') {
    fail("expected '}' at end of JSON object");
  }
  advance_char();
  stack_.pop_back();
}


void reader::skip_value() {
  const std::size_t base_depth = stack_.size();

  while (true) {
    switch (peek()) {
      case token_kind::null_val:     consume_null(); break;
      case token_kind::bool_val:     (void)read_bool(); break;
      case token_kind::int_val:      (void)read_int(); break;
      case token_kind::double_val:   (void)read_double(); break;
      case token_kind::string_val:   (void)read_string(); break;
      case token_kind::array_start:  begin_array(); break;
      case token_kind::array_end:    end_array(); break;
      case token_kind::object_start: begin_object(); break;
      case token_kind::object_end:   end_object(); break;
      case token_kind::end_of_input:
        fail("unexpected end of input while skipping JSON value");
    }

    if (stack_.size() == base_depth) {
      return;
    }

    if (stack_.back().kind == container_kind::object && stack_.back().expect_key) {
      if (peek() != token_kind::object_end) {
        (void)read_key();
      }
    }
  }
}


void reader::ensure_eof() {
  skip_ws();
  if (!eof()) {
    fail("unexpected trailing characters after JSON root value");
  }
}


} // namespace conserv::schema::json
