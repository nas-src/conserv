export module conserv.http.server:path_params;

import std;


namespace conserv::http::server {


/// @brief Одна пара `{имя, значение}` параметра, извлечённого из пути маршрута.
///
/// Не владеет памятью строк: `name` указывает на имя параметра в узле `radix_tree`,
/// а `value` — на срез внутри URL-декодированного пути `request_context::path()`.
export
struct path_param_entry {
  std::string_view name;  ///< Имя параметра из шаблона маршрута (например, `"id"`).
  std::string_view value; ///< Фактическое значение сегмента из URL запроса (например, `"42"`).
};


/// @brief Zero-allocation контейнер параметров пути для одного HTTP-запроса.
///
/// Хранит до `max_params` параметров в фиксированном стековом массиве внутри
/// `request_context`, что полностью исключает динамические аллокации при маршрутизации.
/// Поддерживает откат (`truncate()`) для бэктрекинга при обходе дерева маршрутов.
///
/// @code
/// if (auto user_id = ctx.params().get_as<std::uint64_t>("id")) {
///   // используем *user_id
/// }
/// @endcode
export
class path_params {
public:
  /// @brief Максимальное количество параметров пути в одном маршруте.
  static constexpr std::size_t max_params = 16;

  /// @brief Создаёт пустой контейнер параметров пути.
  path_params() noexcept = default;

  /// @brief Возвращает количество извлечённых параметров пути.
  std::size_t size() const noexcept;

  /// @brief Проверяет, пуст ли список параметров.
  /// @return `true`, если ни один параметр не извлечён; иначе `false`.
  bool empty() const noexcept;

  /// @brief Ищет параметр по имени и возвращает его строковое значение.
  /// @param name Имя параметра маршрута.
  /// @return Значение параметра или `std::nullopt`, если параметр не найден.
  std::optional<std::string_view> get(std::string_view name) const noexcept;

  /// @brief Возвращает указатель на первый извлечённый параметр.
  const path_param_entry* begin() const noexcept;

  /// @brief Возвращает указатель за последний извлечённый параметр.
  const path_param_entry* end() const noexcept;

  /// @brief Добавляет параметр в контейнер (используется роутером при обходе дерева).
  /// @param name Имя параметра.
  /// @param value Значение параметра.
  /// @return `true`, если параметр успешно добавлен; `false`, если достигнут лимит `max_params`.
  bool push(std::string_view name, std::string_view value) noexcept;

  /// @brief Откатывает количество параметров до сохранённой позиции (для бэктрекинга в Radix Tree).
  /// @param new_count Целевой размер списка параметров.
  void truncate(std::size_t new_count) noexcept;

  /// @brief Очищает все параметры перед следующим запросом в `keep-alive` соединении.
  void clear() noexcept;

private:
  std::array<path_param_entry, max_params> entries_{};
  std::size_t                              count_ = 0;
};


} // namespace conserv::http::server
