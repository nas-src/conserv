export module conserv:scope_exit;

import std;


namespace conserv {


/// @brief RAII-обёртка, выполняющая переданный функтор при выходе из области видимости.
///
/// Позволяет гарантировать освобождение ресурсов или откат состояния при любом выходе
/// из блока кода (включая ранний `return` или выброс исключения), если действие не было отменено
/// вызовом `release()`.
///
/// @tparam Fn Тип вызываемого объекта (функтора или лямбда-выражения).
///
/// @code
/// int fd = ::open("file.txt", O_RDONLY);
/// conserv::scope_exit close_fd([fd] {
///   if (fd != -1) ::close(fd);
/// });
/// @endcode
export
template <typename Fn>
class scope_exit {
public:
  /// @brief Создаёт охранник области видимости с заданным функтором.
  /// @param fn Функция или функтор, который будет вызван в деструкторе.
  explicit scope_exit(Fn fn) noexcept(std::is_nothrow_move_constructible_v<Fn>)
      : fn_(std::move(fn)) {
  }

  /// @brief Конструктор перемещения. Передаёт ответственность за вызов от `rhs` к `*this`.
  /// @param rhs Исходный объект (после перемещения деактивируется).
  scope_exit(scope_exit&& rhs) noexcept
      : fn_(std::move(rhs.fn_))
      , active_(std::exchange(rhs.active_, false)) {
  }

  /// @brief Вызывает сохранённый функтор, если объект не был деактивирован или перемещён.
  ~scope_exit() noexcept {
    if (active_) {
      fn_();
    }
  }

  scope_exit(const scope_exit&) = delete;
  scope_exit& operator=(const scope_exit&) = delete;

  /// @brief Отменяет выполнение функтора при выходе из области видимости.
  void release() noexcept {
    active_ = false;
  }

private:
  Fn   fn_;
  bool active_ = true;
};


} // namespace conserv