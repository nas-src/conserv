module conserv.http.server;

import std;
import :radix_tree;


namespace conserv::http::server::detail {


std::size_t radix_tree::common_prefix_len(std::string_view a, std::string_view b) noexcept {
  const std::size_t limit = std::min(a.size(), b.size());
  std::size_t i = 0;
  while (i < limit && a[i] == b[i]) {
    ++i;
  }
  return i;
}


radix_tree::node* radix_tree::insert_static_segment(node* parent, std::string_view seg) {
  for (auto& child : parent->static_children) {
    const std::size_t common = common_prefix_len(child->segment, seg);
    if (common == 0) {
      continue;
    }

    // Случай 1: Полное совпадение со сжатым сегментом существующего узла
    if (common == child->segment.size() && common == seg.size()) {
      return child.get();
    }

    // Случай 2: Новый сегмент длиннее существующего узла (спускаемся глубже)
    if (common == child->segment.size()) {
      return insert_static_segment(child.get(), seg.substr(common));
    }

    // Случай 3: Расщепление сжатого узла на общий префикс и два хвоста
    auto split_node = std::make_unique<node>();
    split_node->segment = std::string(seg.substr(0, common));

    child->segment.erase(0, common);
    node* split_raw = split_node.get();
    split_raw->static_children.push_back(std::move(child));
    child = std::move(split_node);

    if (common == seg.size()) {
      return split_raw;
    }

    auto tail_node = std::make_unique<node>();
    tail_node->segment = std::string(seg.substr(common));
    node* tail_raw = tail_node.get();
    split_raw->static_children.push_back(std::move(tail_node));
    return tail_raw;
  }

  auto created = std::make_unique<node>();
  created->segment = std::string(seg);
  node* raw = created.get();
  parent->static_children.push_back(std::move(created));
  return raw;
}


bool radix_tree::lookup_node(
  const node* curr,
  std::string_view rest,
  path_params& params,
  const node*& out_matched
) noexcept {
  // Убираем ведущие '/' между сегментами
  while (!rest.empty() && rest.front() == '/') {
    rest.remove_prefix(1);
  }

  if (rest.empty()) {
    if (curr->is_leaf()) {
      out_matched = curr;
      return true;
    }
    // Проверяем wildcard для пустого хвоста (например, "/files/*path" при запросе "/files/")
    if (curr->wildcard_child && curr->wildcard_child->is_leaf()) {
      const std::size_t saved = params.size();
      if (params.push(curr->wildcard_child->param_name, std::string_view{})) {
        out_matched = curr->wildcard_child.get();
        return true;
      }
      params.truncate(saved);
    }
    return false;
  }

  const auto slash = rest.find('/');
  const std::string_view seg = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
  const std::string_view next_rest = (slash == std::string_view::npos) ? std::string_view{} : rest.substr(slash + 1);

  // 1. Статические ветки (с поддержкой сжатых узлов внутри одного сегмента)
  if (const node* target = match_static_segment(curr, seg)) {
    if (lookup_node(target, next_rest, params, out_matched)) {
      return true;
    }
  }

  // 2. Параметрическая ветка `{param}` с откатом при неудаче
  if (curr->param_child) {
    const std::size_t saved = params.size();
    if (params.push(curr->param_child->param_name, seg)) {
      if (lookup_node(curr->param_child.get(), next_rest, params, out_matched)) {
        return true;
      }
      params.truncate(saved);
    }
  }

  // 3. Wildcard-ветка `*filepath` (захватывает весь остаток пути `rest`)
  if (curr->wildcard_child && curr->wildcard_child->is_leaf()) {
    const std::size_t saved = params.size();
    if (params.push(curr->wildcard_child->param_name, rest)) {
      out_matched = curr->wildcard_child.get();
      return true;
    }
    params.truncate(saved);
  }

  return false;
}


const radix_tree::node* radix_tree::match_static_segment(const node* parent, std::string_view seg) noexcept {
  const node* curr = parent;
  std::string_view rem = seg;

  while (!rem.empty()) {
    const node* next = nullptr;
    for (const auto& child : curr->static_children) {
      if (rem.starts_with(child->segment)) {
        next = child.get();
        rem.remove_prefix(child->segment.size());
        break;
      }
    }
    if (next == nullptr) {
      return nullptr;
    }
    curr = next;
  }
  return curr;
}


radix_tree::radix_tree()
  : root_(std::make_unique<node>()) {
}


void radix_tree::insert(
  http::method method,
  std::string_view pattern,
  erased_route_handler handler
) {
  if (pattern.empty() || pattern.front() != '/') {
    throw invalid_argument("route pattern must start with '/'");
  }

  node* curr = root_.get();
  std::string_view rest = pattern.substr(1); // Пропускаем ведущий '/'

  while (!rest.empty()) {
    const auto slash = rest.find('/');
    const std::string_view seg = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    const bool has_more = (slash != std::string_view::npos);
    rest = has_more ? rest.substr(slash + 1) : std::string_view{};

    if (seg.empty()) {
      // Игнорируем завершающий слэш или двойные слэши, если путь не корневой
      continue;
    }

    if (seg.front() == '*') {
      if (has_more && !rest.empty()) {
        throw invalid_argument("wildcard segment '*name' must be the last segment in route pattern");
      }

      const std::string_view name = seg.substr(1);
      if (name.empty()) {
        throw invalid_argument("wildcard segment must specify a parameter name");
      }

      if (!curr->wildcard_child) {
        curr->wildcard_child = std::make_unique<node>();
        curr->wildcard_child->is_wildcard = true;
        curr->wildcard_child->param_name = std::string(name);
      } else if (curr->wildcard_child->param_name != name) {
        throw invalid_argument("conflicting wildcard parameter names at the same route prefix");
      }

      curr = curr->wildcard_child.get();
      break;
    }

    if (seg.size() >= 3 && seg.front() == '{' && seg.back() == '}') {
      const std::string_view name = seg.substr(1, seg.size() - 2);
      if (name.empty() || name.find_first_of("{}/") != std::string_view::npos) {
        throw invalid_argument("invalid parameter name in route pattern");
      }
      if (!curr->param_child) {
        curr->param_child = std::make_unique<node>();
        curr->param_child->is_param = true;
        curr->param_child->param_name = std::string(name);
      } else if (curr->param_child->param_name != name) {
        throw invalid_argument("conflicting parameter names at the same route prefix");
      }
      curr = curr->param_child.get();
      continue;
    }

    // Статический сегмент: ищем или создаём дочерний узел (с поддержкой сжатия префиксов)
    curr = insert_static_segment(curr, seg);
  }

  for (auto& entry : curr->handlers) {
    if (entry.method == method) {
      throw invalid_argument("duplicate route handler for the same HTTP method and path");
    }
  }
  curr->handlers.push_back(method_entry{method, std::move(handler)});
}


radix_tree::match_result radix_tree::lookup(
  http::method method,
  std::string_view path,
  path_params& out_params
) const noexcept {
  out_params.clear();
  if (path.empty() || path.front() != '/') {
    return {};
  }

  const node* matched_node = nullptr;
  if (!lookup_node(root_.get(), path.substr(1), out_params, matched_node) || matched_node == nullptr) {
    out_params.clear();
    return {};
  }

  for (const auto& entry : matched_node->handlers) {
    if (entry.method == method) {
      return match_result{
        .match_status = match_result::status::found,
        .handler = &entry.handler,
        .allowed_methods = &matched_node->handlers,
      };
    }
  }

  // Если запрошен HEAD, а зарегистрирован только GET — можно автоматически маршрутизировать в GET
  if (method == http::method::head) {
    for (const auto& entry : matched_node->handlers) {
      if (entry.method == http::method::get) {
        return match_result{
          .match_status = match_result::status::found,
          .handler = &entry.handler,
          .allowed_methods = &matched_node->handlers,
        };
      }
    }
  }

  return match_result{
    .match_status = match_result::status::method_not_allowed,
    .handler = nullptr,
    .allowed_methods = &matched_node->handlers,
  };
}


} // namespace conserv::http::server::detail