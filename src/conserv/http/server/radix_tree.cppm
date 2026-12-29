export module conserv.http.server:radix_tree;

import std;
import conserv.http;
import :handler_binder;


namespace conserv::http::server::detail {


/// @brief Сжатое префиксное дерево (Radix Tree) для быстрой маршрутизации HTTP-запросов.
///
/// Поддерживает три вида сегментов с приоритетом при поиске:
/// 1. Статические сегменты (с автоматическим сжатием общих префиксов внутри сегмента),
///    например `"/api/v1/users/me"`.
/// 2. Именованные параметры в фигурных скобках (`"/users/{id}/posts/{post_id}"`)
///    с откатом (`backtracking`) при несовпадении последующих сегментов.
/// 3. Wildcard-хвосты (`"/static/*filepath"`), захватывающие весь остаток пути.
///
/// Автоматически различает `404 Not Found` и `405 Method Not Allowed` (со списком
/// разрешённых методов для заголовка `Allow`), а также поддерживает fallback `HEAD -> GET`.
class radix_tree {
public:
  /// @brief Связка HTTP-метода и зарегистрированного обработчика в узле дерева.
  struct method_entry {
    http::method         method;
    erased_route_handler handler;
  };

  /// @brief Узел префиксного дерева маршрутов
  struct node {
    std::string                        segment;        ///< Статический сегмент или сжатый общий префикс.
    std::string                        param_name;     ///< Имя параметра (для `param_child` и `wildcard_child`).
    bool                               is_param = false;
    bool                               is_wildcard = false;
    std::vector<std::unique_ptr<node>> static_children;
    std::unique_ptr<node>              param_child;
    std::unique_ptr<node>              wildcard_child;
    std::vector<method_entry>          handlers;

    /// @brief Проверяет, имеет ли узел хотя бы один зарегистрированный обработчик.
    bool is_leaf() const noexcept {
      return !handlers.empty();
    }
  };

  /// @brief Результат поиска маршрута в дереве.
  struct match_result {
    enum class status {
      found,              ///< Найдены и путь, и обработчик для запрошенного метода.
      not_found,          ///< Путь не соответствует ни одному зарегистрированному шаблону (`404`).
      method_not_allowed, ///< Путь найден, но для данного HTTP-метода нет обработчика (`405`).
    };

    status                           match_status = status::not_found;
    const erased_route_handler*      handler = nullptr;
    const std::vector<method_entry>* allowed_methods = nullptr;
  };

public:
  /// @brief Создаёт пустое дерево маршрутов с корневым узлом.
  radix_tree();

  radix_tree(const radix_tree&) = delete;
  radix_tree& operator=(const radix_tree&) = delete;

  /// @brief Регистрирует обработчик для указанного HTTP-метода и шаблона пути.
  void insert(
    http::method method,
    std::string_view pattern,
    erased_route_handler handler
  );

  /// @brief Выполняет поиск обработчика по HTTP-методу и декодированному пути запроса.
  ///
  /// В процессе обхода дерева заполняет `out_params` значениями захваченных параметров.
  /// Если для пути зарегистрирован только `GET`, а пришёл `HEAD`, возвращает обработчик `GET`.
  match_result lookup(
    http::method method,
    std::string_view path,
    path_params& out_params
  ) const noexcept;

private:
  /// @brief Вычисляет длину общего префикса двух строк.
  static std::size_t common_prefix_len(
    std::string_view a,
    std::string_view b
  ) noexcept;

  /// @brief Вставляет статический сегмент в дочерние узлы `parent` с расщеплением общих префиксов.
  static node* insert_static_segment(
    node* parent,
    std::string_view seg
  );

  /// @brief Рекурсивно ищет терминальный узел для оставшейся части пути `rest` с поддержкой отката.
  static bool lookup_node(
    const node* curr,
    std::string_view rest,
    path_params& params,
    const node*& out_matched
  ) noexcept;

  static const node* match_static_segment(
    const node* parent,
    std::string_view seg
  ) noexcept;

private:
  std::unique_ptr<node> root_;
};


} // namespace conserv::http::server::detail