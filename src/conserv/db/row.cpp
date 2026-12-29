module conserv.db;

import std;
import conserv;
import :row;


namespace conserv::db {


row::row(column_names_ptr column_names, std::vector<value> values) noexcept
  : column_names_(std::move(column_names))
  , values_(std::move(values)) {
}


std::size_t row::size() const noexcept {
  return values_.size();
}


std::span<const std::string> row::column_names() const noexcept {
  if (!column_names_) {
    return {};
  }
  return *column_names_;
}


bool row::is_null(std::size_t index) const {
  return std::holds_alternative<std::nullptr_t>(at_raw(index));
}


bool row::is_null(std::string_view name) const {
  return is_null(column_index(name));
}


const value& row::at_raw(std::size_t index) const {
  if (index >= values_.size()) {
    throw out_of_range("db::row column index out of range");
  }
  return values_[index];
}


const value& row::at_raw(std::string_view name) const {
  return at_raw(column_index(name));
}


std::size_t row::column_index(std::string_view name) const {
  if (column_names_) {
    for (std::size_t i = 0; i < column_names_->size(); ++i) {
      if ((*column_names_)[i] == name) {
        return i;
      }
    }
  }
  throw invalid_argument(std::format("column '{}' does not exist in db::row", name));
}


} // namespace conserv::db