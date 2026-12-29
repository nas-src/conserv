module conserv.ioc;

import std;
import conserv;

namespace conserv::ioc {


scope_context::scope_context(ioc::scope level, scope_context* parent)
  : level_(level)
  , parent_(parent)
  , app_mutex_(level == scope::app ? std::make_unique<std::mutex>() : nullptr) {
}


scope_context::~scope_context() {
  close();
}


scope scope_context::level() const noexcept {
  return level_;
}


void scope_context::close() noexcept {
  if (closed_) {
    return;
  }
  closed_ = true;

  while (!creation_order_.empty()) {
    creation_order_.pop_back();
  }
  cache_.clear();
}


std::shared_ptr<void> scope_context::find_cached(std::type_index key) const noexcept {
  if (level_ == scope::app) {
    std::lock_guard lock(*app_mutex_);
    if (const auto it = cache_.find(key); it != cache_.end()) {
      return it->second;
    }
    return nullptr;
  }

  if (const auto it = cache_.find(key); it != cache_.end()) {
    return it->second;
  }
  return nullptr;
}


void scope_context::store_cached(std::type_index key, std::shared_ptr<void> ptr) {
  cache_.insert_or_assign(key, ptr);
  creation_order_.push_back(std::move(ptr));
}


void scope_context::record_transient(std::shared_ptr<void> ptr) {
  if (level_ == scope::app) {
    std::lock_guard lock(*app_mutex_);
    creation_order_.push_back(std::move(ptr));
  } else {
    creation_order_.push_back(std::move(ptr));
  }
}


container::container()
  : root_scope_(scope::app, nullptr) {
}


scope_context& container::app_scope() noexcept {
  return root_scope_;
}


scope_context container::make_scope(scope level) {
  if (level == scope::app) {
    throw invalid_argument("cannot create child scope with scope::app level");
  }
  return scope_context(level, &root_scope_);
}


void container::close() noexcept {
  root_scope_.close();
}


} // namespace conserv::ioc