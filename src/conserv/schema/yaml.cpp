module conserv.schema;

import std;
import conserv;
import conserv.io;
import :error;
import :mapping;
import :yaml;


namespace conserv::schema::yaml {
namespace {


std::string_view strip_inline_comment(std::string_view line) noexcept {
  char quote = 0;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char ch = line[i];
    if (quote != 0) {
      if (quote == '"' && ch == '\\' && i + 1 < line.size()) {
        ++i;
        continue;
      }
      if (quote == '\'' && ch == '\'' && i + 1 < line.size() && line[i + 1] == '\'') {
        ++i;
        continue;
      }
      if (ch == quote) {
        quote = 0;
      }
      continue;
    }

    if (ch == '"' || ch == '\'') {
      quote = ch;
    } else if (ch == '#' && (i == 0 || line[i - 1] == ' ' || line[i - 1] == '\t')) {
      return line.substr(0, i);
    }
  }
  return line;
}


std::string_view trim_right(std::string_view sv) noexcept {
  while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
    sv.remove_suffix(1);
  }
  return sv;
}


std::string_view trim(std::string_view sv) noexcept {
  while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
    sv.remove_prefix(1);
  }
  return trim_right(sv);
}


std::size_t find_mapping_colon(std::string_view sv) noexcept {
  char quote = 0;
  for (std::size_t i = 0; i < sv.size(); ++i) {
    const char ch = sv[i];
    if (quote != 0) {
      if (quote == '"' && ch == '\\' && i + 1 < sv.size()) {
        ++i;
        continue;
      }
      if (quote == '\'' && ch == '\'' && i + 1 < sv.size() && sv[i + 1] == '\'') {
        ++i;
        continue;
      }
      if (ch == quote) {
        quote = 0;
      }
      continue;
    }

    if (ch == '"' || ch == '\'') {
      quote = ch;
    } else if (ch == ':') {
      if (i + 1 == sv.size() || sv[i + 1] == ' ' || sv[i + 1] == '\t') {
        return i;
      }
    }
  }
  return std::string_view::npos;
}


bool is_seq_item(std::string_view sv) noexcept {
  return sv == "-" || sv.starts_with("- ");
}


std::string unescape_double_quoted(std::string_view inner, std::size_t line_num) {
  std::string out;
  out.reserve(inner.size());
  for (std::size_t i = 0; i < inner.size(); ++i) {
    const char ch = inner[i];
    if (ch != '\\') {
      out.push_back(ch);
      continue;
    }
    if (i + 1 >= inner.size()) {
      throw parse_error(line_num, i + 1, "unterminated escape in double-quoted YAML string");
    }
    const char esc = inner[++i];
    switch (esc) {
      case '"':  out.push_back('"'); break;
      case '\\': out.append("\\"); break;
      case '/':  out.push_back('/'); break;
      case 'b':  out.push_back('\b'); break;
      case 'f':  out.push_back('\f'); break;
      case 'n':  out.push_back('\n'); break;
      case 'r':  out.push_back('\r'); break;
      case 't':  out.push_back('\t'); break;
      case '0':  out.push_back('\0'); break;
      default:
        throw parse_error(line_num, i + 1, std::format("unsupported escape '\\{}' in YAML string", esc));
    }
  }
  return out;
}


std::string unescape_single_quoted(std::string_view inner) {
  std::string out;
  out.reserve(inner.size());
  for (std::size_t i = 0; i < inner.size(); ++i) {
    if (inner[i] == '\'' && i + 1 < inner.size() && inner[i + 1] == '\'') {
      out.push_back('\'');
      ++i;
    } else {
      out.push_back(inner[i]);
    }
  }
  return out;
}


bool needs_yaml_quotes(std::string_view s) noexcept {
  if (s.empty()) {
    return true;
  }

  if (s == "null" || s == "Null" || s == "NULL" || s == "~" ||
      s == "true" || s == "True" || s == "TRUE" ||
      s == "false" || s == "False" || s == "FALSE" ||
      s == "---" || s == "...") {
    return true;
  }

  if (s.front() == ' ' || s.back() == ' ' ||
      s.front() == '-' || s.front() == '?' || s.front() == ':' ||
      s.front() == '[' || s.front() == ']' || s.front() == '{' || s.front() == '}' ||
      s.front() == '#' || s.front() == '&' || s.front() == '*' || s.front() == '!' ||
      s.front() == '|' || s.front() == '>' || s.front() == '\'' || s.front() == '"') {
    return true;
  }

  for (std::size_t i = 0; i < s.size(); ++i) {
    const char ch = s[i];
    if (static_cast<unsigned char>(ch) < 0x20u || ch == '#') {
      return true;
    }
    if (ch == ':' && (i + 1 == s.size() || s[i + 1] == ' ')) {
      return true;
    }
  }

  double dv = 0.0;
  if (auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), dv);
      ec == std::errc{} && ptr == s.data() + s.size()) {
    return true;
  }
  return false;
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


void writer::before_scalar() {
  wrote_any_ = true;
  auto& out = active_buffer();
  if (after_key_) {
    out.append(": ");
    after_key_ = false;
    return;
  }
  if (!stack_.empty() && stack_.back().kind == scope_kind::array) {
    auto& top = stack_.back();
    if (top.has_elements) {
      out.push_back('\n');
      out.append(top.indent, ' ');
    }
    top.has_elements = true;
    out.append("- ");
  }
}


void writer::write_formatted_string(std::string_view s, std::size_t indent) {
  wrote_any_ = true;
  auto& out = active_buffer();

  if (s.find('\n') != std::string_view::npos) {
    out.append("|\n");
    const std::size_t child_indent = indent + opts_.indent_size;
    std::size_t pos = 0;
    while (pos < s.size()) {
      const auto nl = s.find('\n', pos);
      const std::string_view line = (nl == std::string_view::npos)
        ? s.substr(pos)
        : s.substr(pos, nl - pos);
      out.append(child_indent, ' ');
      out.append(line);
      if (nl == std::string_view::npos) {
        break;
      }
      out.push_back('\n');
      pos = nl + 1;
    }
    return;
  }

  if (!needs_yaml_quotes(s)) {
    out.append(s);
    return;
  }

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
        out.push_back(static_cast<char>(ch));
        break;
    }
  }
  out.push_back('"');
}


void writer::write_null() {
  before_scalar();
  active_buffer().append("null");
}


void writer::write_bool(bool v) {
  before_scalar();
  active_buffer().append(v ? "true" : "false");
}


void writer::write_int(std::int64_t v) {
  before_scalar();
  char tmp[32];
  auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v);
  active_buffer().append(tmp, static_cast<std::size_t>(ptr - tmp));
}


void writer::write_double(double v) {
  if (!std::isfinite(v)) {
    throw schema_error("cannot serialize non-finite floating-point value (NaN/Infinity) to YAML");
  }
  before_scalar();
  char tmp[64];
  auto [ptr, ec] = std::to_chars(tmp, tmp + sizeof(tmp), v);
  active_buffer().append(tmp, static_cast<std::size_t>(ptr - tmp));
}


void writer::write_string(std::string_view s) {
  before_scalar();
  const std::size_t cur_indent = stack_.empty() ? 0 : stack_.back().indent;
  write_formatted_string(s, cur_indent);
}


void writer::begin_array() {
  wrote_any_ = true;
  auto& out = active_buffer();
  std::size_t new_indent = 0;

  if (after_key_) {
    after_key_ = false;
    new_indent = stack_.empty() ? 0 : (stack_.back().indent + opts_.indent_size);
    after_seq_dash_ = false;
    out.append(":\n");
    out.append(new_indent, ' ');
  } else if (!stack_.empty() && stack_.back().kind == scope_kind::array) {
    auto& top = stack_.back();
    if (top.has_elements) {
      out.push_back('\n');
      out.append(top.indent, ' ');
    }
    top.has_elements = true;
    out.append("- ");
    new_indent = top.indent + opts_.indent_size;
    after_seq_dash_ = true;
  }

  stack_.push_back(scope_state{.kind = scope_kind::array, .indent = new_indent, .has_elements = false});
}


void writer::end_array() {
  if (stack_.empty() || stack_.back().kind != scope_kind::array) {
    throw schema_error("yaml::writer: mismatched end_array()");
  }
  auto& out = active_buffer();
  if (!stack_.back().has_elements) {
    if (stack_.size() > 1 && stack_[stack_.size() - 2].kind == scope_kind::object) {
      const std::size_t trim_len = 1 + stack_.back().indent;
      if (out.size() >= trim_len) {
        out.resize(out.size() - trim_len);
      }
      out.append(" []");
    } else {
      out.append("[]");
    }
  }
  stack_.pop_back();
}


void writer::begin_object() {
  wrote_any_ = true;
  auto& out = active_buffer();
  std::size_t new_indent = 0;

  if (after_key_) {
    after_key_ = false;
    new_indent = stack_.empty() ? 0 : (stack_.back().indent + opts_.indent_size);
    after_seq_dash_ = false;
  } else if (!stack_.empty() && stack_.back().kind == scope_kind::array) {
    auto& top = stack_.back();
    if (top.has_elements) {
      out.push_back('\n');
      out.append(top.indent, ' ');
    }
    top.has_elements = true;
    out.append("- ");
    new_indent = top.indent + 2;
    after_seq_dash_ = true;
  }

  stack_.push_back(scope_state{.kind = scope_kind::object, .indent = new_indent, .has_elements = false});
}


void writer::write_key(std::string_view key) {
  if (stack_.empty() || stack_.back().kind != scope_kind::object || after_key_) {
    throw schema_error("yaml::writer: unexpected write_key()");
  }
  auto& top = stack_.back();
  auto& out = active_buffer();

  if (!top.has_elements) {
    if (stack_.size() > 1 && stack_[stack_.size() - 2].kind == scope_kind::object) {
      out.append(":\n");
      out.append(top.indent, ' ');
    } else if (after_seq_dash_) {
      after_seq_dash_ = false;
    }
  } else {
    out.push_back('\n');
    out.append(top.indent, ' ');
  }

  top.has_elements = true;
  write_formatted_string(key, top.indent);
  after_key_ = true;
}


void writer::end_object() {
  if (stack_.empty() || stack_.back().kind != scope_kind::object || after_key_) {
    throw schema_error("yaml::writer: mismatched end_object()");
  }
  auto& out = active_buffer();
  if (!stack_.back().has_elements) {
    if (stack_.size() > 1 && stack_[stack_.size() - 2].kind == scope_kind::object) {
      out.append(": {}");
    } else {
      out.append("{}");
    }
  }
  stack_.pop_back();
}


bool writer::needs_flush() const noexcept {
  return stream_dst_ != nullptr && chunk_buf_.size() >= k_chunk_size;
}


awaitable<void> writer::flush() {
  if (str_dst_ != nullptr) {
    if (wrote_any_ && !str_dst_->empty() && str_dst_->back() != '\n') {
      str_dst_->push_back('\n');
    }
    co_return;
  }

  if (stream_dst_ != nullptr) {
    if (wrote_any_ && (chunk_buf_.empty() || chunk_buf_.back() != '\n')) {
      chunk_buf_.push_back('\n');
    }
    if (!chunk_buf_.empty()) {
      co_await stream_dst_->write_all(std::as_bytes(std::span{chunk_buf_}));
      chunk_buf_.clear();
    }
  }
}


reader::reader(std::string_view text)
  : mem_src_(text) {
  parse_lines_from(mem_src_);
  loaded_ = true;
}


reader::reader(io::read_stream& stream)
  : stream_src_(&stream) {
}


bool reader::needs_refill() const noexcept {
  return stream_src_ != nullptr && !loaded_;
}


awaitable<void> reader::refill() {
  if (loaded_) {
    co_return;
  }
  loaded_ = true;

  std::string storage;
  if (stream_src_ != nullptr) {
    std::array<std::byte, 8192> chunk{};
    while (true) {
      const std::size_t n = co_await stream_src_->read(chunk);
      if (n == 0) {
        break;
      }
      storage.append(reinterpret_cast<const char*>(chunk.data()), n);
    }
  }
  parse_lines_from(storage);
}


void reader::parse_lines_from(std::string_view text) {
  std::size_t pos = 0;
  std::size_t line_num = 1;

  while (pos <= text.size()) {
    const auto nl = text.find('\n', pos);
    std::string_view raw_line = (nl == std::string_view::npos)
      ? text.substr(pos)
      : text.substr(pos, nl - pos);
    if (!raw_line.empty() && raw_line.back() == '\r') {
      raw_line.remove_suffix(1);
    }

    std::size_t indent = 0;
    while (indent < raw_line.size() && raw_line[indent] == ' ') {
      ++indent;
    }
    if (indent < raw_line.size() && raw_line[indent] == '\t') {
      throw parse_error(line_num, indent + 1, "tabs are not allowed for YAML indentation");
    }

    const std::string_view after_indent = raw_line.substr(indent);
    const std::string_view cleaned = trim_right(strip_inline_comment(after_indent));

    lines_.push_back(line_info{
      .line_num = line_num,
      .indent = indent,
      .content = std::string(cleaned),
      .raw = std::string(after_indent),
    });

    if (nl == std::string_view::npos) {
      break;
    }
    pos = nl + 1;
    ++line_num;
  }

  skip_empty_lines();
  if (idx_ < lines_.size() && lines_[idx_].content == "---") {
    ++idx_;
    skip_empty_lines();
  }
}


void reader::skip_empty_lines() noexcept {
  while (idx_ < lines_.size() && lines_[idx_].content.empty()) {
    ++idx_;
  }
}


void reader::advance_parent_sequence_if_needed() {
  if (!stack_.empty() && stack_.back().kind == frame_kind::object) {
    stack_.back().expect_key = true;
    return;
  }
  if (!stack_.empty() && stack_.back().kind == frame_kind::array) {
    skip_empty_lines();
    const std::size_t seq_indent = stack_.back().indent;
    if (idx_ < lines_.size() && lines_[idx_].indent == seq_indent && is_seq_item(lines_[idx_].content)) {
      const std::string_view rest = trim(std::string_view{lines_[idx_].content}.substr(2));
      if (rest == "|" || rest == ">") {
        const std::size_t ln = lines_[idx_].line_num;
        inline_scalar_ = parse_block_scalar(seq_indent, rest == ">");
        inline_line_ = ln;
      } else if (find_mapping_colon(rest) != std::string_view::npos) {
        lines_[idx_].indent = seq_indent + 2;
        lines_[idx_].content = std::string(rest);
        stack_.back().item_ready = true;
      } else {
        inline_line_ = lines_[idx_].line_num;
        inline_scalar_ = std::string(rest);
        ++idx_;
      }
    }
  }
}


token_kind reader::classify_scalar(std::string_view token) const noexcept {
  token = trim(token);
  if (token.empty() || token == "null" || token == "Null" || token == "NULL" || token == "~") {
    return token_kind::null_val;
  }
  if ((token.size() >= 2 && token.front() == '"' && token.back() == '"') ||
      (token.size() >= 2 && token.front() == '\'' && token.back() == '\'')) {
    return token_kind::string_val;
  }
  if (token == "true" || token == "True" || token == "TRUE" ||
      token == "false" || token == "False" || token == "FALSE") {
    return token_kind::bool_val;
  }
  if (token == "[]") {
    return token_kind::array_start;
  }
  if (token == "{}") {
    return token_kind::object_start;
  }

  std::int64_t iv = 0;
  if (auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), iv);
      ec == std::errc{} && ptr == token.data() + token.size()) {
    return token_kind::int_val;
  }
  double dv = 0.0;
  if (auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), dv);
      ec == std::errc{} && ptr == token.data() + token.size() && std::isfinite(dv)) {
    return token_kind::double_val;
  }
  return token_kind::string_val;
}


std::string reader::parse_scalar_string(std::string_view token, std::size_t line_num) const {
  token = trim(token);
  if (token.size() >= 2 && token.front() == '"' && token.back() == '"') {
    return unescape_double_quoted(token.substr(1, token.size() - 2), line_num);
  }
  if (token.size() >= 2 && token.front() == '\'' && token.back() == '\'') {
    return unescape_single_quoted(token.substr(1, token.size() - 2));
  }
  return std::string(token);
}


std::string reader::parse_block_scalar(std::size_t parent_indent, bool folded) {
  ++idx_;
  std::string out;
  std::optional<std::size_t> block_indent;
  bool first_line = true;

  while (idx_ < lines_.size()) {
    const auto& ln = lines_[idx_];
    if (trim_right(ln.raw).empty()) {
      if (block_indent.has_value()) {
        out.push_back('\n');
      }
      ++idx_;
      continue;
    }
    if (ln.indent <= parent_indent) {
      break;
    }
    if (!block_indent.has_value()) {
      block_indent = ln.indent;
    }
    if (!first_line) {
      out.push_back(folded ? ' ' : '\n');
    }
    first_line = false;
    const std::size_t extra = (ln.indent > *block_indent) ? (ln.indent - *block_indent) : 0;
    out.append(extra, ' ');
    out.append(trim_right(ln.raw));
    ++idx_;
  }
  if (!out.empty() && out.back() != '\n') {
    out.push_back('\n');
  }
  return out;
}


token_kind reader::peek() {
  if (inline_empty_array_) {
    return token_kind::array_start;
  }
  if (inline_empty_object_) {
    return token_kind::object_start;
  }
  if (inline_scalar_.has_value()) {
    return classify_scalar(*inline_scalar_);
  }

  if (!stack_.empty()) {
    const auto& top = stack_.back();
    if (top.kind == frame_kind::array && top.pending_null_value) {
      return token_kind::array_end;
    }
    if (top.kind == frame_kind::object) {
      if (top.pending_null_value) {
        if (!top.expect_key) {
          return token_kind::null_val;
        }
        return token_kind::object_end;
      }
      skip_empty_lines();
      if (idx_ >= lines_.size() || lines_[idx_].content == "..." || lines_[idx_].indent < top.indent) {
        return token_kind::object_end;
      }
      if (top.expect_key) {
        if (lines_[idx_].indent > top.indent) {
          throw parse_error(lines_[idx_].line_num, lines_[idx_].indent + 1, "unexpected indentation in YAML mapping");
        }
        if (is_seq_item(lines_[idx_].content)) {
          return token_kind::object_end;
        }
        return token_kind::string_val;
      }
    } else if (top.kind == frame_kind::array) {
      if (top.item_ready) {
        return token_kind::object_start;
      }
      skip_empty_lines();
      if (idx_ >= lines_.size() || lines_[idx_].content == "..." || lines_[idx_].indent < top.indent) {
        return token_kind::array_end;
      }
      if (lines_[idx_].indent > top.indent) {
        throw parse_error(lines_[idx_].line_num, lines_[idx_].indent + 1, "unexpected indentation in YAML sequence");
      }
      if (!is_seq_item(lines_[idx_].content)) {
        return token_kind::array_end;
      }
    }
  }

  skip_empty_lines();
  if (idx_ >= lines_.size() || lines_[idx_].content == "...") {
    return token_kind::end_of_input;
  }

  const auto& cur = lines_[idx_];
  if (is_seq_item(cur.content)) {
    return token_kind::array_start;
  }
  if (find_mapping_colon(cur.content) != std::string_view::npos) {
    return token_kind::object_start;
  }
  return classify_scalar(cur.content);
}


void reader::consume_null() {
  if (inline_scalar_.has_value()) {
    if (classify_scalar(*inline_scalar_) != token_kind::null_val) {
      throw type_mismatch_error("expected null value in YAML");
    }
    inline_scalar_.reset();
  } else if (!stack_.empty() && stack_.back().pending_null_value) {
    stack_.back().pending_null_value = false;
  } else {
    skip_empty_lines();
    if (idx_ >= lines_.size() || classify_scalar(lines_[idx_].content) != token_kind::null_val) {
      throw type_mismatch_error("expected null value in YAML");
    }
    ++idx_;
  }
  advance_parent_sequence_if_needed();
}


bool reader::read_bool() {
  std::string raw;
  if (inline_scalar_.has_value()) {
    raw = std::move(*inline_scalar_);
    inline_scalar_.reset();
  } else {
    skip_empty_lines();
    if (idx_ >= lines_.size()) {
      throw parse_error(1, 1, "unexpected end of YAML input while expecting boolean");
    }
    raw = lines_[idx_++].content;
  }

  const std::string_view t = trim(raw);
  bool result = false;
  if (t == "true" || t == "True" || t == "TRUE") {
    result = true;
  } else if (t == "false" || t == "False" || t == "FALSE") {
    result = false;
  } else {
    throw type_mismatch_error(std::format("expected boolean in YAML, got '{}'", t));
  }

  advance_parent_sequence_if_needed();
  return result;
}


std::int64_t reader::read_int() {
  std::string raw;
  if (inline_scalar_.has_value()) {
    raw = std::move(*inline_scalar_);
    inline_scalar_.reset();
  } else {
    skip_empty_lines();
    if (idx_ >= lines_.size()) {
      throw parse_error(1, 1, "unexpected end of YAML input while expecting integer");
    }
    raw = lines_[idx_++].content;
  }

  const std::string_view t = trim(raw);
  std::int64_t iv = 0;
  auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), iv);
  if (ec != std::errc{} || ptr != t.data() + t.size()) {
    throw type_mismatch_error(std::format("expected integer in YAML, got '{}'", t));
  }

  advance_parent_sequence_if_needed();
  return iv;
}


double reader::read_double() {
  std::string raw;
  if (inline_scalar_.has_value()) {
    raw = std::move(*inline_scalar_);
    inline_scalar_.reset();
  } else {
    skip_empty_lines();
    if (idx_ >= lines_.size()) {
      throw parse_error(1, 1, "unexpected end of YAML input while expecting number");
    }
    raw = lines_[idx_++].content;
  }

  const std::string_view t = trim(raw);
  double dv = 0.0;
  auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), dv);
  if (ec != std::errc{} || ptr != t.data() + t.size() || !std::isfinite(dv)) {
    throw type_mismatch_error(std::format("expected number in YAML, got '{}'", t));
  }

  advance_parent_sequence_if_needed();
  return dv;
}


std::string reader::read_string() {
  std::string val;
  if (inline_scalar_.has_value()) {
    val = parse_scalar_string(*inline_scalar_, inline_line_);
    inline_scalar_.reset();
  } else {
    skip_empty_lines();
    if (idx_ >= lines_.size()) {
      throw parse_error(1, 1, "unexpected end of YAML input while expecting string");
    }
    const auto& cur = lines_[idx_];
    val = parse_scalar_string(cur.content, cur.line_num);
    ++idx_;
  }

  advance_parent_sequence_if_needed();
  return val;
}


void reader::begin_array() {
  if (inline_empty_array_) {
    inline_empty_array_ = false;
    stack_.push_back(frame_state{.kind = frame_kind::array, .indent = 0, .expect_key = false, .pending_null_value = true});
    return;
  }
  skip_empty_lines();
  if (idx_ < lines_.size() && trim(lines_[idx_].content) == "[]") {
    ++idx_;
    stack_.push_back(frame_state{.kind = frame_kind::array, .indent = 0, .expect_key = false, .pending_null_value = true});
    return;
  }
  if (idx_ >= lines_.size() || !is_seq_item(lines_[idx_].content)) {
    throw type_mismatch_error("expected YAML sequence");
  }
  const std::size_t seq_indent = lines_[idx_].indent;
  stack_.push_back(frame_state{.kind = frame_kind::array, .indent = seq_indent, .expect_key = false, .pending_null_value = false});

  const std::string_view rest = trim(std::string_view{lines_[idx_].content}.substr(2));
  if (rest == "|" || rest == ">") {
    const std::size_t ln = lines_[idx_].line_num;
    inline_scalar_ = parse_block_scalar(seq_indent, rest == ">");
    inline_line_ = ln;
  } else if (find_mapping_colon(rest) != std::string_view::npos) {
    lines_[idx_].indent = seq_indent + 2;
    lines_[idx_].content = std::string(rest);
    stack_.back().item_ready = true;
  } else {
    inline_line_ = lines_[idx_].line_num;
    inline_scalar_ = std::string(rest);
    ++idx_;
  }
}


void reader::end_array() {
  if (stack_.empty() || stack_.back().kind != frame_kind::array) {
    throw schema_error("yaml::reader: mismatched end_array()");
  }
  stack_.pop_back();
  advance_parent_sequence_if_needed();
}


void reader::begin_object() {
  if (!stack_.empty() && stack_.back().kind == frame_kind::array) {
    stack_.back().item_ready = false;
  }
  if (inline_empty_object_) {
    inline_empty_object_ = false;
    stack_.push_back(frame_state{.kind = frame_kind::object, .indent = 0, .expect_key = true, .pending_null_value = true});
    return;
  }
  skip_empty_lines();
  if (idx_ < lines_.size() && trim(lines_[idx_].content) == "{}") {
    ++idx_;
    stack_.push_back(frame_state{.kind = frame_kind::object, .indent = 0, .expect_key = true, .pending_null_value = true});
    return;
  }
  if (idx_ >= lines_.size() || find_mapping_colon(lines_[idx_].content) == std::string_view::npos) {
    throw type_mismatch_error("expected YAML mapping");
  }
  stack_.push_back(frame_state{.kind = frame_kind::object, .indent = lines_[idx_].indent, .expect_key = true, .pending_null_value = false});
}


std::string reader::read_key() {
  if (stack_.empty() || stack_.back().kind != frame_kind::object || !stack_.back().expect_key) {
    throw schema_error("yaml::reader: unexpected read_key()");
  }
  skip_empty_lines();
  auto& cur = lines_[idx_];
  const std::size_t colon = find_mapping_colon(cur.content);
  if (colon == std::string_view::npos) {
    throw parse_error(cur.line_num, cur.indent + 1, "expected 'key: value' entry in YAML");
  }

  std::string key = parse_scalar_string(std::string_view{cur.content}.substr(0, colon), cur.line_num);
  const std::string_view rhs = trim(std::string_view{cur.content}.substr(colon + 1));
  const std::size_t map_indent = stack_.back().indent;
  const std::size_t line_num = cur.line_num;

  stack_.back().expect_key = false;

  if (rhs == "|" || rhs == ">") {
    inline_scalar_ = parse_block_scalar(map_indent, rhs == ">");
    inline_line_ = line_num;
  } else if (rhs == "[]") {
    inline_empty_array_ = true;
    ++idx_;
  } else if (rhs == "{}") {
    inline_empty_object_ = true;
    ++idx_;
  } else if (!rhs.empty()) {
    inline_scalar_ = std::string(rhs);
    inline_line_ = line_num;
    ++idx_;
  } else {
    ++idx_;
    skip_empty_lines();
    if (idx_ >= lines_.size() || lines_[idx_].indent <= map_indent) {
      stack_.back().pending_null_value = true;
    }
  }

  return key;
}


void reader::end_object() {
  if (stack_.empty() || stack_.back().kind != frame_kind::object || !stack_.back().expect_key) {
    throw schema_error("yaml::reader: mismatched end_object()");
  }
  stack_.pop_back();
  advance_parent_sequence_if_needed();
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
        throw parse_error(1, 1, "unexpected end of input while skipping YAML value");
    }

    if (stack_.size() == base_depth) {
      if (!stack_.empty() && stack_.back().kind == frame_kind::object) {
        stack_.back().expect_key = true;
      }
      return;
    }

    if (stack_.back().kind == frame_kind::object && stack_.back().expect_key) {
      if (peek() != token_kind::object_end) {
        (void)read_key();
      }
    }
  }
}


void reader::ensure_eof() {
  skip_empty_lines();
  if (idx_ < lines_.size() && lines_[idx_].content == "...") {
    ++idx_;
    skip_empty_lines();
  }
  if (idx_ < lines_.size()) {
    throw parse_error(lines_[idx_].line_num, lines_[idx_].indent + 1, "unexpected trailing YAML content");
  }
}


} // namespace conserv::schema::yaml
