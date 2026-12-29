module conserv.schema;

import std;
import conserv;
import :value;


namespace conserv::schema {


value::value(std::nullptr_t) noexcept
  : data_(nullptr) {
}


value::value(bool v) noexcept
  : data_(v) {
}


value::value(std::string v) noexcept
  : data_(std::move(v)) {
}


value::value(std::string_view v)
  : data_(std::string(v)) {
}


value::value(const char* v)
  : data_(std::string(v)) {
}


value::value(array v) noexcept
  : data_(std::move(v)) {
}


value::value(object v) noexcept
  : data_(std::move(v)) {
}


const value::storage_type& value::data() const noexcept {
  return data_;
}


value::storage_type& value::data() noexcept {
  return data_;
}


bool value::is_null() const noexcept {
  return std::holds_alternative<std::nullptr_t>(data_);
}


bool value::is_bool() const noexcept {
  return std::holds_alternative<bool>(data_);
}


bool value::is_int() const noexcept {
  return std::holds_alternative<std::int64_t>(data_);
}


bool value::is_uint() const noexcept {
  return std::holds_alternative<std::uint64_t>(data_);
}


bool value::is_float() const noexcept {
  return std::holds_alternative<double>(data_);
}


bool value::is_number() const noexcept {
  return is_int() || is_uint() || is_float();
}


bool value::is_string() const noexcept {
  return std::holds_alternative<std::string>(data_);
}


bool value::is_array() const noexcept {
  return std::holds_alternative<array>(data_);
}


bool value::is_object() const noexcept {
  return std::holds_alternative<object>(data_);
}


value& value::operator[](std::string_view key) {
  if (is_null()) {
    data_ = object{};
  }
  auto* obj = std::get_if<object>(&data_);
  if (!obj) {
    throw type_mismatch_error("operator[key] called on non-object schema::value");
  }
  if (auto it = obj->find(key); it != obj->end()) {
    return it->second;
  }
  auto [inserted, _] = obj->emplace(std::string(key), value{});
  return inserted->second;
}


const value& value::operator[](std::string_view key) const noexcept {
  static const value null_singleton{};
  if (const auto* obj = std::get_if<object>(&data_)) {
    if (auto it = obj->find(key); it != obj->end()) {
      return it->second;
    }
  }
  return null_singleton;
}


value& value::operator[](std::size_t index) {
  auto* arr = std::get_if<array>(&data_);
  if (!arr) {
    throw type_mismatch_error("operator[index] called on non-array schema::value");
  }
  if (index >= arr->size()) {
    throw out_of_range("schema::value array index out of range");
  }
  return (*arr)[index];
}


const value& value::operator[](std::size_t index) const {
  const auto* arr = std::get_if<array>(&data_);
  if (!arr) {
    throw type_mismatch_error("operator[index] called on non-array schema::value");
  }
  if (index >= arr->size()) {
    throw out_of_range("schema::value array index out of range");
  }
  return (*arr)[index];
}


bool value::contains(std::string_view key) const noexcept {
  if (const auto* obj = std::get_if<object>(&data_)) {
    return obj->contains(key);
  }
  return false;
}


std::size_t value::size() const noexcept {
  if (const auto* obj = std::get_if<object>(&data_)) return obj->size();
  if (const auto* arr = std::get_if<array>(&data_)) return arr->size();
  if (const auto* str = std::get_if<std::string>(&data_)) return str->size();
  return 0;
}


} // namespace conserv::schema