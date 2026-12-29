export module conserv.ioc;

import std;
import conserv;


namespace conserv::ioc {


/// @brief Уровень времени жизни зависимости в IoC-контейнере.
export
enum class scope {
  app,       ///< Один экземпляр на всё время жизни корневого контейнера (`container`).
  request,   ///< Один экземпляр на время жизни дочернего скоупа (например, одного HTTP-запроса).
  transient, ///< Новый экземпляр создаётся при каждом разрешении зависимости без кэширования.
};


/// @brief Точка кастомизации (trait) для декларативного описания фабрики типа `T`.
///
/// Специализируйте этот шаблон для своих сервисов и компонентов, указав константу
/// `lifetime` (`conserv::ioc::scope`) и статический метод `create(...)`, возвращающий
/// `T` или `conserv::awaitable<T>`. Аргументы `create(...)` разрешаются автоматически
/// из текущего или родительского `scope_context`.
///
/// @tparam T Регистрируемый тип зависимости.
///
/// @code
/// template <>
/// struct conserv::ioc::provider<user_service> {
///   static constexpr auto lifetime = conserv::ioc::scope::request;
///
///   static conserv::awaitable<user_service> create(db_pool& pool, current_user& user) {
///     co_return user_service(pool, user);
///   }
/// };
/// @endcode
export
template <typename T>
struct provider {
  static constexpr bool is_specialized = false;
};


/// @brief Готовый базовый класс для специализации `provider<T>` через конструктор `T(Deps&...)`.
///
/// Позволяет зарегистрировать тип в одну строку без ручного написания метода `create(...)`,
/// если конструктор класса `T` напрямую принимает ссылки на свои зависимости `Deps...`.
///
/// @tparam T Создаваемый тип зависимости.
/// @tparam Lifetime Уровень времени жизни (`scope::app`, `scope::request` или `scope::transient`).
/// @tparam Deps Типы зависимостей, передаваемых по ссылке в конструктор `T`.
///
/// @code
/// template <>
/// struct conserv::ioc::provider<order_service>
///   : conserv::ioc::auto_provider<order_service, conserv::ioc::scope::request, db_pool, audit_logger> {};
/// @endcode
export
template <typename T, scope Lifetime, typename... Deps>
struct auto_provider {
  static constexpr scope lifetime = Lifetime;

  static T create(Deps&... deps) {
    return T(deps...);
  }
};


namespace detail {


template <typename T>
concept has_provider = requires {
  { provider<T>::lifetime } -> std::convertible_to<scope>;
  &provider<T>::create;
};

template <typename T>
std::type_index type_key() noexcept {
  return std::type_index(typeid(std::remove_cvref_t<T>));
}

struct resolve_node : intrusive_list_hook<> {
  std::type_index type;

  explicit resolve_node(std::type_index t) noexcept
    : type(t) {
  }
};

using resolve_stack = intrusive_list<resolve_node>;


} // namespace detail


/// @brief Активный контекст скоупа (`app` или `request`), управляющий кэшем и временем жизни зависимостей.
///
/// Обеспечивает ленивое асинхронное разрешение графа зависимостей с детекцией циклов,
/// регистрацию внешних объектов по ссылке через `put()` и гарантированное разрушение
/// всех созданных в скоупе экземпляров в обратном порядке (LIFO) при вызове `close()`
/// или разрушении объекта.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///       Для уровня `scope::app` доступ к кэшу потокобезопасен; для `scope::request`
///       предназначен для работы в рамках одного запроса.
export
class scope_context {
public:
  scope_context(const scope_context&) = delete;
  scope_context& operator=(const scope_context&) = delete;

  scope_context(scope_context&&) noexcept = default;
  scope_context& operator=(scope_context&&) noexcept = default;

  /// @brief Автоматически закрывает скоуп и разрушает все созданные в нём объекты в порядке LIFO.
  ~scope_context();

  /// @brief Возвращает уровень времени жизни данного скоупа (`scope::app` или `scope::request`).
  scope level() const noexcept;

  /// @brief Помещает готовый внешний экземпляр `T` в текущий скоуп по ссылке (без захвата владения).
  ///
  /// Объект становится доступен всем фабрикам и вызовам `get<T>()` в этом скоупе и его дочерних скоупах.
  ///
  /// @tparam T Тип внешнего объекта.
  /// @param instance Ссылка на существующий объект (должен жить не меньше времени жизни скоупа).
  /// @throws conserv::logic_error Если скоуп уже закрыт (`close()`).
  template <typename T>
  void put(T& instance) {
    if (closed_) {
      throw logic_error("cannot put instance into a closed scope_context");
    }

    auto non_owning = std::shared_ptr<void>(
      const_cast<void*>(static_cast<const void*>(std::addressof(instance))),
      [](void*) noexcept {}
    );

    if (level_ == scope::app) {
      std::lock_guard lock(*app_mutex_);
      cache_.insert_or_assign(detail::type_key<T>(), std::move(non_owning));
    } else {
      cache_.insert_or_assign(detail::type_key<T>(), std::move(non_owning));
    }
  }

  /// @brief Асинхронно получает экземпляр зависимости `T` из текущего или родительского скоупа.
  ///
  /// Если объект уже находится в кэше (создан ранее или добавлен через `put()`), возвращается
  /// существующий экземпляр; иначе вызывается `provider<T>::create(...)` с автоматическим
  /// разрешением всех его зависимостей.
  ///
  /// @tparam T Запрашиваемый тип зависимости.
  /// @return Ссылка на экземпляр `T`.
  /// @throws conserv::logic_error Если скоуп закрыт, зависимость не найдена, нарушена иерархия скоупов
  ///                              или обнаружена циклическая зависимость.
  template <typename T>
  awaitable<std::remove_cvref_t<T>&> get() {
    detail::resolve_stack stack;
    co_return co_await resolve_typed<std::remove_cvref_t<T>>(stack);
  }

  /// @brief Закрывает скоуп и разрушает все созданные в нём объекты в порядке LIFO.
  ///
  /// Повторные вызовы безопасны и ничего не делают.
  void close() noexcept;

private:
  friend class container;

  explicit scope_context(ioc::scope level, scope_context* parent = nullptr);

  std::shared_ptr<void> find_cached(std::type_index key) const noexcept;
  void store_cached(std::type_index key, std::shared_ptr<void> ptr);
  void record_transient(std::shared_ptr<void> ptr);

  template <typename T>
  awaitable<T&> resolve_typed(detail::resolve_stack& stack) {
    if (closed_) {
      throw logic_error("cannot resolve dependency from a closed scope_context");
    }

    const auto key = detail::type_key<T>();

    // 1. Проверяем текущий скоуп (включая объекты, переданные через put())
    if (auto cached = find_cached(key)) {
      co_return *static_cast<T*>(cached.get());
    }

    // 2. Проверяем родительский app-скоуп (для объектов, переданных через container::put())
    if (parent_ != nullptr) {
      if (auto parent_cached = parent_->find_cached(key)) {
        co_return *static_cast<T*>(parent_cached.get());
      }
    }

    // 3. Если для типа не специализирован provider<T>, он обязан был прийти через put()
    if constexpr (!detail::has_provider<T>) {
      throw logic_error(std::format(
        "dependency '{}' has no provider<T> specialization and was not provided via put()",
        key.name()
      ));
    } else {
      constexpr scope target_scope = provider<T>::lifetime;

      if constexpr (target_scope == scope::app) {
        if (level_ != scope::app) {
          if (!parent_) {
            throw logic_error("root app scope is missing for app-scoped dependency");
          }
          co_return co_await parent_->resolve_typed<T>(stack);
        }
      } else if constexpr (target_scope == scope::request) {
        if (level_ == scope::app) {
          throw logic_error(std::format(
            "cannot resolve request-scoped dependency '{}' from app scope",
            key.name()
          ));
        }
      }

      bool circular = std::ranges::any_of(stack, [key](const detail::resolve_node& n) {
        return n.type == key;
      });
      if (circular) {
        throw logic_error("circular dependency detected");
      }

      detail::resolve_node current{key};
      stack.push_back(current);

      using create_fn_t = decltype(&provider<T>::create);
      using args_tuple = typename callable_traits<create_fn_t>::args_tuple;

      auto created = co_await invoke_create<T, args_tuple>(
        stack,
        std::make_index_sequence<std::tuple_size_v<args_tuple>>{}
      );

      if constexpr (target_scope == scope::transient) {
        record_transient(created);
        co_return *created;
      } else if constexpr (target_scope == scope::app) {
        std::lock_guard lock(*app_mutex_);
        if (const auto it = cache_.find(key); it != cache_.end()) {
          co_return *static_cast<T*>(it->second.get());
        }
        store_cached(key, created);
        co_return *created;
      } else {
        store_cached(key, created);
        co_return *created;
      }
    }
  }

  template <typename T, typename ArgsTuple, std::size_t... Is>
  awaitable<std::shared_ptr<T>> invoke_create(
    detail::resolve_stack& stack,
    std::index_sequence<Is...>
  ) {
    auto resolved_args = std::tuple<std::remove_cvref_t<std::tuple_element_t<Is, ArgsTuple>>&...>{
      (co_await resolve_typed<std::remove_cvref_t<std::tuple_element_t<Is, ArgsTuple>>>(stack))...
    };

    using raw_ret = typename callable_traits<decltype(&provider<T>::create)>::return_type;
    if constexpr (is_awaitable_v<raw_ret>) {
      co_return std::make_shared<T>(co_await std::apply(&provider<T>::create, resolved_args));
    } else {
      co_return std::make_shared<T>(std::apply(&provider<T>::create, resolved_args));
    }
  }

private:
  ioc::scope                                                 level_;
  scope_context*                                             parent_ = nullptr;
  std::unordered_map<std::type_index, std::shared_ptr<void>> cache_;
  std::vector<std::shared_ptr<void>>                         creation_order_;
  mutable std::unique_ptr<std::mutex>                        app_mutex_;
  bool                                                       closed_ = false;
};


/// @brief Корневой IoC-контейнер приложения: владеет `scope::app` и порождает дочерние скоупы.
///
/// Является точкой входа для управления графом зависимостей на уровне всего приложения.
/// Потокобезопасен при параллельном создании дочерних скоупов (`make_scope()`)
/// и разрешении `app`-синглтонов из разных рабочих потоков.
///
/// @note Тип является некопируемым и неперемещаемым (`non-copyable`, `non-movable`),
///       чтобы указатель на корневой `app_scope` в дочерних скоупах оставался валидным.
///
/// @code
/// conserv::ioc::container ioc;
/// ioc.put(app_cfg);
///
/// auto req_scope = ioc.make_scope();
/// req_scope.put(request_ctx);
/// auto& service = co_await req_scope.get<user_service>();
/// @endcode
export
class container {
public:
  /// @brief Создаёт корневой IoC-контейнер уровня `scope::app`.
  container();

  container(const container&) = delete;
  container& operator=(const container&) = delete;

  /// @brief Помещает готовый внешний экземпляр `T` в корневой `scope::app` по ссылке (без захвата владения).
  ///
  /// Объект становится доступен всем фабрикам и вызовам `get<T>()` как в корневом контейнере,
  /// так и во всех дочерних скоупах (`scope::request`).
  ///
  /// @tparam T Тип внешнего объекта.
  /// @param instance Ссылка на существующий объект (должен жить не меньше самого `container`).
  /// @return Ссылка на `*this` для цепочки вызовов.
  /// @throws conserv::logic_error Если корневой скоуп уже закрыт (`close()`).
  template <typename T>
  container& put(T& instance) {
    root_scope_.put(instance);
    return *this;
  }

  /// @brief Асинхронно получает экземпляр зависимости `T` уровня `scope::app` или `scope::transient`.
  /// @tparam T Запрашиваемый тип зависимости.
  /// @return Ссылка на экземпляр `T`.
  /// @throws conserv::logic_error Если скоуп закрыт, тип не зарегистрирован, требует `scope::request`
  ///                              или обнаружена циклическая зависимость.
  template <typename T>
  awaitable<std::remove_cvref_t<T>&> get() {
    return root_scope_.get<T>();
  }

  /// @brief Возвращает ссылку на корневой скоуп приложения (`scope::app`).
  scope_context& app_scope() noexcept;

  /// @brief Создаёт новый изолированный дочерний скоуп (по умолчанию `scope::request`).
  /// @param level Уровень создаваемого скоупа (не может быть `scope::app`).
  /// @return Новый экземпляр `scope_context`, связанный с корневым `app_scope`.
  /// @throws conserv::invalid_argument Если передан `scope::app`.
  scope_context make_scope(ioc::scope level = ioc::scope::request);

  /// @brief Закрывает корневой скоуп и разрушает все созданные `app`-синглтоны в порядке LIFO.
  void close() noexcept;

private:
  scope_context root_scope_;
};


} // namespace conserv::ioc
