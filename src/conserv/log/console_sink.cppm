export module conserv.log:console_sink;

import std;
import :sink;


namespace conserv::log {


/// @brief Настройки консольного приёмника.
export
struct console_sink_options {
  bool colors           = true;  ///< Использовать ANSI-цвета (автоматически отключаются, если вывод не в TTY).
  bool include_location = false; ///< Добавлять `file:line` к сообщениям уровня `error` и `fatal`.
  bool error_to_stderr  = true;  ///< Направлять `warn`, `error`, `fatal` в `stderr`, остальные — в `stdout`.
};


/// @brief Приёмник логов для вывода в консоль (`stdout` / `stderr`).
///
/// Форматирует записи пачкой (батчем) и выводит их одним системным вызовом `fwrite`
/// в стандартный поток вывода или ошибок с автоматическим определением терминала (TTY).
export
class console_sink final : public sink {
public:
  /// @brief Создаёт консольный приёмник с заданными параметрами и определяет поддержку TTY.
  /// @param opts Настройки цветового оформления, фильтрации потоков и вывода места вызова.
  explicit console_sink(console_sink_options opts = {}) noexcept;

  /// @brief Форматирует и записывает батч записей лога в `stdout` и/или `stderr`.
  /// @param batch Срез записей, накопленных фоновым потоком.
  void write_batch(std::span<const log_record> batch) override;

  /// @brief Принудительно сбрасывает буферы `stdout` и `stderr`.
  void flush() override;

private:
  console_sink_options opts_{};
  bool                 stdout_is_tty_ = false;
  bool                 stderr_is_tty_ = false;
};


/// @brief Создаёт консольный приёмник логов в виде `std::shared_ptr<sink>`.
/// @param opts Настройки консольного вывода.
/// @return Указатель на созданный экземпляр `console_sink`.
export
inline std::shared_ptr<sink> make_console_sink(console_sink_options opts = {}) {
  return std::make_shared<console_sink>(std::move(opts));
}


} // namespace conserv::log
