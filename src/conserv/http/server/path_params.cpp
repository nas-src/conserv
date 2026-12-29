module conserv.http.server;

import std;
import :path_params;


namespace conserv::http::server {


std::size_t path_params::size() const noexcept {
  return count_;
}


bool path_params::empty() const noexcept {
  return count_ == 0;
}


std::optional<std::string_view> path_params::get(std::string_view name) const noexcept {
  for (std::size_t i = 0; i < count_; ++i) {
    if (entries_[i].name == name) {
      return entries_[i].value;
    }
  }
  return std::nullopt;
}


const path_param_entry* path_params::begin() const noexcept {
  return entries_.data();
}


const path_param_entry* path_params::end() const noexcept {
  return entries_.data() + count_;
}


bool path_params::push(std::string_view name, std::string_view value) noexcept {
  if (count_ >= max_params) {
    return false;
  }
  entries_[count_++] = path_param_entry{name, value};
  return true;
}


void path_params::truncate(std::size_t new_count) noexcept {
  if (new_count < count_) {
    count_ = new_count;
  }
}


void path_params::clear() noexcept {
  count_ = 0;
}


} // namespace conserv::http::server
