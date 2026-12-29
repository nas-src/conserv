module conserv.schema;

import std;
import conserv;
import conserv.db;
import :error;
import :mapping;
import :json;
import :db;

namespace conserv::schema::db {

row_reader::row_reader(const conserv::db::row& r) noexcept
  : row_(r) {
}


bool row_reader::needs_refill() const noexcept {
  return false;
}


awaitable<void> row_reader::refill() {
  co_return;
}


const conserv::db::value& row_reader::current_cell() const {
  if (col_idx_ >= row_.size()) {
    throw schema_error("db::row_reader: column index out of range");
  }
  return row_.at_raw(col_idx_);
}

void row_reader::advance_column() noexcept {
  ++col_idx_;
  expect_key_ = true;
}

token_kind row_reader::peek() {
  if (nested_json_.has_value()) {
    return nested_json_->peek();
  }

  if (!in_row_object_) {
    return token_kind::object_start;
  }

  if (col_idx_ >= row_.size()) {
    return token_kind::object_end;
  }

  if (expect_key_) {
    return token_kind::string_val;
  }

  const auto cell = current_cell();
  return std::visit([](const auto& v) -> token_kind {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::same_as<T, std::nullptr_t>) {
      return token_kind::null_val;
    } else if constexpr (std::same_as<T, bool>) {
      return token_kind::bool_val;
    } else if constexpr (std::same_as<T, std::int64_t>) {
      return token_kind::int_val;
    } else if constexpr (std::same_as<T, double>) {
      return token_kind::double_val;
    } else if constexpr (std::same_as<T, std::string> ||
                         std::same_as<T, uuid> ||
                         std::same_as<T, std::chrono::year_month_day> ||
                         std::same_as<T, std::chrono::system_clock::time_point>) {
      return token_kind::string_val;
    } else {
      throw type_mismatch_error("unsupported value alternative in db::row_reader");
    }
  }, cell);
}

void row_reader::consume_null() {
  if (nested_json_.has_value()) {
    nested_json_->consume_null();
    return;
  }

  if (!in_row_object_ || expect_key_ || !std::holds_alternative<std::nullptr_t>(current_cell())) {
    throw type_mismatch_error("expected NULL in db::row cell");
  }
  advance_column();
}

bool row_reader::read_bool() {
  if (nested_json_.has_value()) {
    return nested_json_->read_bool();
  }

  const auto cell = current_cell();
  bool result = false;
  if (const auto* b = std::get_if<bool>(&cell)) {
    result = *b;
  } else if (const auto* i = std::get_if<std::int64_t>(&cell)) {
    result = (*i != 0);
  } else {
    throw type_mismatch_error("expected boolean or integer in db::row cell");
  }
  advance_column();
  return result;
}

std::int64_t row_reader::read_int() {
  if (nested_json_.has_value()) {
    return nested_json_->read_int();
  }

  const auto cell = current_cell();
  if (const auto* i = std::get_if<std::int64_t>(&cell)) {
    advance_column();
    return *i;
  }
  throw type_mismatch_error("expected integer in db::row cell");
}

double row_reader::read_double() {
  if (nested_json_.has_value()) {
    return nested_json_->read_double();
  }

  const auto cell = current_cell();
  double result = 0.0;
  if (const auto* d = std::get_if<double>(&cell)) {
    result = *d;
  } else if (const auto* i = std::get_if<std::int64_t>(&cell)) {
    result = static_cast<double>(*i);
  } else if (const auto* s = std::get_if<std::string>(&cell)) {
    const auto* end = s->data() + s->size();
    auto [ptr, ec] = std::from_chars(s->data(), end, result);
    if (ec != std::errc{} || ptr != end) {
      throw type_mismatch_error(std::format("invalid numeric string '{}' in db::row cell", *s));
    }
  } else {
    throw type_mismatch_error("expected numeric value in db::row cell");
  }
  advance_column();
  return result;
}

std::string row_reader::read_string() {
  if (nested_json_.has_value()) {
    return nested_json_->read_string();
  }

  const auto cell = current_cell();
  std::string result = std::visit([](const auto& v) -> std::string {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::same_as<T, std::string>) {
      return v;
    } else if constexpr (std::same_as<T, uuid>) {
      return v.to_string();
    } else if constexpr (std::same_as<T, std::chrono::year_month_day>) {
      return std::format("{:%F}", v);
    } else if constexpr (std::same_as<T, std::chrono::system_clock::time_point>) {
      return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::microseconds>(v));
    } else if constexpr (std::same_as<T, std::vector<std::byte>>) {
      if (v.size() == uuid::byte_size) {
        uuid::bytes_type arr{};
        std::memcpy(arr.data(), v.data(), uuid::byte_size);
        return uuid{arr}.to_string();
      }
      return std::string(reinterpret_cast<const char*>(v.data()), v.size());
    } else {
      throw type_mismatch_error("expected string-convertible value in db::row cell");
    }
  }, cell);

  advance_column();
  return result;
}

void row_reader::begin_array() {
  if (nested_json_.has_value()) {
    nested_json_->begin_array();
    ++nested_depth_;
    return;
  }

  nested_cell_.emplace(current_cell());
  if (const auto* s = std::get_if<std::string>(&*nested_cell_)) {
    nested_json_.emplace(std::string_view{*s});
    nested_json_->begin_array();
    nested_depth_ = 1;
    return;
  }
  nested_cell_.reset();
  throw type_mismatch_error("expected JSON array string in db::row cell");
}

void row_reader::end_array() {
  if (!nested_json_.has_value() || nested_depth_ == 0) {
    throw schema_error("db::row_reader: mismatched end_array()");
  }

  nested_json_->end_array();
  --nested_depth_;
  if (nested_depth_ == 0) {
    nested_json_->ensure_eof();
    nested_json_.reset();
    nested_cell_.reset();
    advance_column();
  }
}

void row_reader::begin_object() {
  if (nested_json_.has_value()) {
    nested_json_->begin_object();
    ++nested_depth_;
    return;
  }

  if (!in_row_object_) {
    in_row_object_ = true;
    expect_key_ = true;
    return;
  }

  nested_cell_.emplace(current_cell());
  if (const auto* s = std::get_if<std::string>(&*nested_cell_)) {
    nested_json_.emplace(std::string_view{*s});
    nested_json_->begin_object();
    nested_depth_ = 1;
    return;
  }
  nested_cell_.reset();
  throw type_mismatch_error("expected JSON object string in db::row cell");
}

std::string row_reader::read_key() {
  if (nested_json_.has_value()) {
    return nested_json_->read_key();
  }

  if (!in_row_object_ || !expect_key_ || col_idx_ >= row_.size()) {
    throw schema_error("db::row_reader: unexpected read_key()");
  }
  const auto names = row_.column_names();
  if (col_idx_ >= names.size()) {
    throw schema_error("db::row has no column names metadata required for schema mapping");
  }
  expect_key_ = false;
  return names[col_idx_];
}

void row_reader::end_object() {
  if (nested_json_.has_value()) {
    nested_json_->end_object();
    --nested_depth_;
    if (nested_depth_ == 0) {
      nested_json_->ensure_eof();
      nested_json_.reset();
      nested_cell_.reset();
      advance_column();
    }
    return;
  }

  if (!in_row_object_ || col_idx_ < row_.size()) {
    throw schema_error("db::row_reader: mismatched end_object()");
  }
  in_row_object_ = false;
}

void row_reader::skip_value() {
  if (nested_json_.has_value()) {
    nested_json_->skip_value();
    return;
  }

  if (!in_row_object_ || expect_key_ || col_idx_ >= row_.size()) {
    throw schema_error("db::row_reader: unexpected skip_value()");
  }
  advance_column();
}

} // namespace conserv::schema::db
