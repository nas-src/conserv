module conserv.http;

import std;
import conserv;
import :query;
import :url;


namespace conserv::http {
namespace {


// Сравнение сначала по длине, затем лексикографически (с учётом регистра)
struct param_less {
  constexpr bool operator()(std::string_view a, std::string_view b) const noexcept {
    if (a.size() != b.size()) {
      return a.size() < b.size();
    }
    return a < b;
  }
};


constexpr std::string_view param_name_proj(const query_param& p) noexcept {
  return p.name();
}


} // namespace


query_param::query_param(std::string_view name, std::string_view value, bool decode)
  : name_(name)
  , value_(value) {

  if (decode) {
    if (url::needs_decode(name_, true)) {
      if (!url::decode_to(name_, owned_name_, true)) {
        throw invalid_argument("invalid percent-encoding in query parameter name");
      }
    }

    if (url::needs_decode(value_, true)) {
      if (!url::decode_to(value_, owned_value_, true)) {
        throw invalid_argument("invalid percent-encoding in query parameter value");
      }
    }
  }
}


std::string_view query_param::name() const noexcept {
  return owned_name_.empty() ? name_ : owned_name_ ;
}


std::string_view query_param::value() const noexcept {
  return owned_value_.empty() ? value_ : owned_value_;
}


query_param query_param::to_owned() const & {
  query_param owned;
  owned.owned_name_ = std::string(name());
  owned.owned_value_ = std::string(value());
  return owned;
}


query_param query_param::to_owned() && {
  query_param owned;
  owned.owned_name_ = owned_name_.empty() ? std::string(name_) : std::move(owned_name_);
  owned.owned_value_ = owned_value_.empty() ? std::string(value_) : std::move(owned_value_);
  return owned;
}


query_view query_view::parse(std::string_view raw_query, bool decode) {
  query_view result;
  if (raw_query.empty()) {
    return result;
  }

  result.params_.reserve(8);

  for (auto part : raw_query | std::views::split('&')) {
    std::string_view token{part};
    if (token.empty()) {
      continue; // Пропускаем пустые сегменты вроде "a=1&&b=2"
    }

    const auto eq_pos = token.find('=');
    if (eq_pos == std::string_view::npos) {
      result.params_.emplace_back(token, std::string_view{}, decode);
    } else {
      result.params_.emplace_back(token.substr(0, eq_pos), token.substr(eq_pos + 1), decode);
    }
  }

  std::ranges::sort(result.params_, param_less{}, param_name_proj);
  return result;
}


std::span<const query_param> query_view::params() const noexcept {
  return params_;
}


std::span<const query_param> query_view::params(std::string_view name) const noexcept {
  const auto range = std::ranges::equal_range(params_, name, param_less{}, param_name_proj);
  return std::span<const query_param>{range.begin(), range.end()};
}


std::optional<std::string_view> query_view::value(std::string_view name) const noexcept {
  const auto it = std::ranges::lower_bound(params_, name, param_less{}, param_name_proj);
  if (it != params_.end() && it->name() == name) {
    return it->value();
  }
  return std::nullopt;
}


query::query(std::initializer_list<std::pair<std::string_view, std::string_view>> init) {
  owned_params_.reserve(init.size());
  for (const auto& [k, v] : init) {
    append(k, v);
  }
}


query::query(const query_view& view) {
  const auto src = view.params();
  owned_params_.reserve(src.size());
  // view уже отсортирован по param_less
  for (const auto& p : src) {
    owned_params_.push_back(p.to_owned());
  }
}


std::span<const query_param> query::params() const noexcept {
  return owned_params_;
}


std::span<const query_param> query::params(std::string_view name) const noexcept {
  const auto range = std::ranges::equal_range(owned_params_, name, param_less{}, param_name_proj);
  return std::span<const query_param>{range.begin(), range.end()};
}


std::optional<std::string_view> query::value(std::string_view name) const noexcept {
  const auto it = std::ranges::lower_bound(owned_params_, name, param_less{}, param_name_proj);
  if (it != owned_params_.end() && it->name() == name) {
    return it->value();
  }
  return std::nullopt;
}


query& query::set(std::string_view name, std::string_view value) {
  const auto range = std::ranges::equal_range(owned_params_, name, param_less{}, param_name_proj);
  if (range.empty()) {
    owned_params_.insert(range.begin(), query_param(name, value).to_owned());
    return *this;
  }

  *range.begin() = query_param(name, value).to_owned();
  if (range.size() > 1) {
    owned_params_.erase(range.begin() + 1, range.end());
  }
  return *this;
}


query& query::append(std::string_view name, std::string_view value) {
  const auto pos = std::ranges::upper_bound(owned_params_, name, param_less{}, param_name_proj);
  owned_params_.insert(pos, query_param(name, value).to_owned());
  return *this;
}


query& query::erase(std::string_view name) {
  const auto range = std::ranges::equal_range(owned_params_, name, param_less{}, param_name_proj);
  if (!range.empty()) {
    owned_params_.erase(range.begin(), range.end());
  }
  return *this;
}


query& query::clear() noexcept {
  owned_params_.clear();
  return *this;
}


} // namespace conserv::http
