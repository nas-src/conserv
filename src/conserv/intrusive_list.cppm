export module conserv:intrusive_list;

import std;

namespace conserv {


export template <typename T, typename Tag = void>
class intrusive_list;


/// @brief Базовый класс-хук для объектов, включаемых в `intrusive_list<T, Tag>`.
///
/// Обеспечивает самооткрепление (`unlink()`) за O(1) без передачи указателя на список
/// и автоматически удаляет узел из списка при разрушении объекта (`auto_unlink`).
///
/// @tparam Tag Необязательный тип-тег, позволяющий одному классу одновременно состоять
///             в нескольких независимых интрузивных списках.
///
/// @note Копирование и перемещение хука создают непривязанный узел, так как адрес
///       нового объекта отличается от исходного.
export
template <typename Tag = void>
class intrusive_list_hook {
public:
  /// @brief Создаёт непривязанный узел списка.
  intrusive_list_hook() noexcept = default;

  /// @brief Автоматически открепляет узел от списка при разрушении объекта.
  ~intrusive_list_hook() noexcept {
    unlink();
  }

  /// @brief Конструктор копирования (создаёт непривязанный узел).
  intrusive_list_hook(const intrusive_list_hook&) noexcept {}

  /// @brief Оператор присваивания копированием (открепляет текущий узел от списка).
  intrusive_list_hook& operator=(const intrusive_list_hook&) noexcept {
    unlink();
    return *this;
  }

  /// @brief Конструктор перемещения (создаёт непривязанный узел).
  intrusive_list_hook(intrusive_list_hook&&) noexcept {}

  /// @brief Оператор перемещающего присваивания (открепляет текущий узел от списка).
  intrusive_list_hook& operator=(intrusive_list_hook&&) noexcept {
    unlink();
    return *this;
  }

  /// @brief Проверяет, включён ли узел в какой-либо список в данный момент.
  /// @return `true`, если узел привязан к списку; иначе `false`.
  [[nodiscard]] bool is_linked() const noexcept {
    return next_ != nullptr;
  }

  /// @brief Удаляет узел из текущего списка за O(1).
  ///
  /// Безопасен при вызове на уже откреплённом узле (ничего не делает).
  void unlink() noexcept {
    if (!is_linked()) {
      return;
    }
    next_->prev_ = prev_;
    prev_->next_ = next_;
    prev_ = nullptr;
    next_ = nullptr;
  }

private:
  template <typename T, typename U>
  friend class intrusive_list;

  intrusive_list_hook* prev_ = nullptr;
  intrusive_list_hook* next_ = nullptr;
};


/// @brief Обобщённый интрузивный двусвязный список без динамических аллокаций.
///
/// Хранит элементы типа `T`, унаследованные от `intrusive_list_hook<Tag>`.
/// Не владеет памятью элементов, но автоматически открепляет все оставшиеся узлы
/// при разрушении списка. Все операции вставки, удаления и проверки `empty()`
/// выполняются за O(1).
///
/// @tparam T Тип элементов списка (должен наследоваться от `intrusive_list_hook<Tag>`).
/// @tparam Tag Тип-тег хука (по умолчанию `void`).
///
/// @code
/// struct task_node : conserv::intrusive_list_hook<> {
///   int id;
///   explicit task_node(int i) : id(i) {}
/// };
///
/// conserv::intrusive_list<task_node> list;
/// task_node a{1}, b{2};
/// list.push_back(a);
/// list.push_back(b);
/// @endcode
export
template <typename T, typename Tag>
class intrusive_list {
  using hook_type = intrusive_list_hook<Tag>;

public:
  /// @brief Двунаправленный итератор по элементам интрузивного списка.
  /// @tparam IsConst `true` для `const_iterator`, `false` для `iterator`.
  template <bool IsConst>
  class basic_iterator {
  public:
    using iterator_category = std::bidirectional_iterator_tag;
    using iterator_concept  = std::bidirectional_iterator_tag;
    using value_type        = std::remove_const_t<T>;
    using difference_type   = std::ptrdiff_t;
    using pointer           = std::conditional_t<IsConst, const T*, T*>;
    using reference         = std::conditional_t<IsConst, const T&, T&>;

    basic_iterator() noexcept = default;

    explicit basic_iterator(std::conditional_t<IsConst, const hook_type*, hook_type*> node) noexcept
      : node_(node) {
    }

    /// @brief Неявное преобразование из `iterator` в `const_iterator`.
    template <bool OtherConst>
    requires (IsConst && !OtherConst)
    basic_iterator(const basic_iterator<OtherConst>& other) noexcept
      : node_(other.node_) {
    }

    reference operator*() const noexcept {
      return *static_cast<pointer>(node_);
    }

    pointer operator->() const noexcept {
      return static_cast<pointer>(node_);
    }

    basic_iterator& operator++() noexcept {
      node_ = node_->next_;
      return *this;
    }

    basic_iterator operator++(int) noexcept {
      auto tmp = *this;
      ++(*this);
      return tmp;
    }

    basic_iterator& operator--() noexcept {
      node_ = node_->prev_;
      return *this;
    }

    basic_iterator operator--(int) noexcept {
      auto tmp = *this;
      --(*this);
      return tmp;
    }

    friend bool operator==(const basic_iterator&, const basic_iterator&) noexcept = default;

  private:
    friend class intrusive_list;
    std::conditional_t<IsConst, const hook_type*, hook_type*> node_ = nullptr;
  };

  using iterator       = basic_iterator<false>;
  using const_iterator = basic_iterator<true>;

public:
  /// @brief Создаёт итератор по ссылке на элемент списка за O(1).
  /// @param item Ссылка на элемент (должен состоять в списке).
  /// @return Итератор, указывающий на `item`.
  static iterator s_iterator_to(T& item) noexcept {
    return iterator{static_cast<hook_type*>(&item)};
  }

  /// @brief Создаёт константный итератор по константной ссылке на элемент за O(1).
  /// @param item Константная ссылка на элемент (должен состоять в списке).
  /// @return Константный итератор, указывающий на `item`.
  static const_iterator s_iterator_to(const T& item) noexcept {
    return const_iterator{static_cast<const hook_type*>(&item)};
  }

public:
  /// @brief Создаёт пустой интрузивный список.
  intrusive_list() noexcept {
    reset_sentinel();
  }

  /// @brief Открепляет все оставшиеся элементы и очищает фиктивный узел списка.
  ~intrusive_list() noexcept {
    clear();
    sentinel_.prev_ = nullptr;
    sentinel_.next_ = nullptr;
  }

  intrusive_list(const intrusive_list&) = delete;
  intrusive_list& operator=(const intrusive_list&) = delete;

  /// @brief Конструктор перемещения. Переносит все элементы из `rhs` за O(1).
  /// @param rhs Исходный список (после перемещения становится пустым).
  intrusive_list(intrusive_list&& rhs) noexcept {
    move_from(rhs);
  }

  /// @brief Оператор перемещающего присваивания. Очищает текущий список и переносит элементы из `rhs`.
  /// @param rhs Исходный список (после перемещения становится пустым).
  /// @return Ссылка на `*this`.
  intrusive_list& operator=(intrusive_list&& rhs) noexcept {
    if (this != &rhs) {
      clear();
      move_from(rhs);
    }
    return *this;
  }

  /// @brief Проверяет, пуст ли список, за O(1).
  /// @return `true`, если в списке нет элементов; иначе `false`.
  [[nodiscard]] bool empty() const noexcept {
    return sentinel_.next_ == &sentinel_;
  }

  /// @brief Возвращает ссылку на первый элемент списка.
  /// @warning Вызов на пустом списке приводит к неопределённому поведению.
  T& front() noexcept {
    return *static_cast<T*>(sentinel_.next_);
  }

  /// @brief Возвращает константную ссылку на первый элемент списка.
  /// @warning Вызов на пустом списке приводит к неопределённому поведению.
  const T& front() const noexcept {
    return *static_cast<const T*>(sentinel_.next_);
  }

  /// @brief Возвращает ссылку на последний элемент списка.
  /// @warning Вызов на пустом списке приводит к неопределённому поведению.
  T& back() noexcept {
    return *static_cast<T*>(sentinel_.prev_);
  }

  /// @brief Возвращает константную ссылку на последний элемент списка.
  /// @warning Вызов на пустом списке приводит к неопределённому поведению.
  const T& back() const noexcept {
    return *static_cast<const T*>(sentinel_.prev_);
  }

  /// @brief Вставляет элемент в начало списка за O(1).
  /// @param item Элемент для вставки (если уже привязан к списку, предварительно открепляется).
  void push_front(T& item) noexcept {
    insert_before(sentinel_.next_, item);
  }

  /// @brief Вставляет элемент в конец списка за O(1).
  /// @param item Элемент для вставки (если уже привязан к списку, предварительно открепляется).
  void push_back(T& item) noexcept {
    insert_before(&sentinel_, item);
  }

  /// @brief Удаляет первый элемент из списка за O(1) (если список не пуст).
  void pop_front() noexcept {
    if (!empty()) {
      sentinel_.next_->unlink();
    }
  }

  /// @brief Удаляет последний элемент из списка за O(1) (если список не пуст).
  void pop_back() noexcept {
    if (!empty()) {
      sentinel_.prev_->unlink();
    }
  }

  /// @brief Вставляет элемент перед указанной позицией `pos` за O(1).
  /// @param pos Итератор позиции вставки.
  /// @param item Вставляемый элемент (если уже привязан, предварительно открепляется).
  /// @return Итератор, указывающий на вставленный элемент `item`.
  iterator insert(const_iterator pos, T& item) noexcept {
    auto* target = const_cast<hook_type*>(pos.node_);
    insert_before(target, item);
    return iterator{&item};
  }

  /// @brief Удаляет элемент в позиции `pos` из списка за O(1).
  /// @param pos Итератор удаляемого элемента.
  /// @return Итератор, указывающий на элемент, следующий за удалённым.
  iterator erase(const_iterator pos) noexcept {
    auto* target = const_cast<hook_type*>(pos.node_);
    auto* next_node = target->next_;
    target->unlink();
    return iterator{next_node};
  }

  /// @brief Открепляет все элементы и делает список пустым.
  void clear() noexcept {
    while (!empty()) {
      sentinel_.next_->unlink();
    }
  }

  /// @brief Возвращает итератор на указанный элемент за O(1).
  /// @param item Ссылка на элемент, состоящий в этом списке.
  /// @return Итератор, указывающий на `item`.
  iterator iterator_to(T& item) noexcept {
    return s_iterator_to(item);
  }

  /// @brief Возвращает константный итератор на указанный элемент за O(1).
  /// @param item Константная ссылка на элемент, состоящий в этом списке.
  /// @return Константный итератор, указывающий на `item`.
  const_iterator iterator_to(const T& item) const noexcept {
    return s_iterator_to(item);
  }

  /// @brief Возвращает итератор на первый элемент списка.
  iterator begin() noexcept {
    return iterator{sentinel_.next_};
  }

  const_iterator begin() const noexcept {
    return const_iterator{sentinel_.next_};
  }

  const_iterator cbegin() const noexcept {
    return const_iterator{sentinel_.next_};
  }

  /// @brief Возвращает итератор на фиктивный элемент за концом списка.
  iterator end() noexcept {
    return iterator{&sentinel_};
  }

  const_iterator end() const noexcept {
    return const_iterator{&sentinel_};
  }

  const_iterator cend() const noexcept {
    return const_iterator{&sentinel_};
  }

private:
  void reset_sentinel() noexcept {
    sentinel_.prev_ = &sentinel_;
    sentinel_.next_ = &sentinel_;
  }

  void insert_before(hook_type* pos, hook_type& item) noexcept {
    if (item.is_linked()) {
      item.unlink();
    }
    item.prev_ = pos->prev_;
    item.next_ = pos;
    pos->prev_->next_ = &item;
    pos->prev_ = &item;
  }

  void move_from(intrusive_list& rhs) noexcept {
    if (rhs.empty()) {
      reset_sentinel();
      return;
    }
    sentinel_.next_ = rhs.sentinel_.next_;
    sentinel_.prev_ = rhs.sentinel_.prev_;
    sentinel_.next_->prev_ = &sentinel_;
    sentinel_.prev_->next_ = &sentinel_;
    rhs.reset_sentinel();
  }

private:
  hook_type sentinel_{};
};


} // namespace conserv