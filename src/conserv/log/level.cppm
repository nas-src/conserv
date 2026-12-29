export module conserv.log:level;

import std;


namespace conserv::log {


/// @brief Уровни важности сообщений логирования.
///
/// Значения упорядочены по возрастанию критичности от подробной трассировки (`trace`)
/// до полного отключения вывода (`off`).
export
enum class level : std::uint8_t {
  trace = 0, ///< Подробная пошаговая трассировка выполнения.
  debug = 1, ///< Отладочная информация для разработки и диагностики.
  info  = 2, ///< Штатные события жизненного цикла приложения.
  warn  = 3, ///< Нештатные ситуации, не нарушающие работу сервиса.
  error = 4, ///< Ошибки выполнения отдельных операций или запросов.
  fatal = 5, ///< Критические сбои, требующие немедленного вмешательства или остановки.
  off   = 6, ///< Полное отключение логирования.
};


/// @brief Возвращает фиксированное 5-символьное строковое имя уровня в верхнем регистре.
/// @param lvl Уровень важности сообщения.
/// @return Представление вида `"TRACE"`, `"DEBUG"`, `"INFO "`, `"WARN "`, `"ERROR"`, `"FATAL"` или `"OFF  "`.
export
constexpr std::string_view level_name(level lvl) noexcept {
  switch (lvl) {
    case level::trace: return "TRACE";
    case level::debug: return "DEBUG";
    case level::info:  return "INFO ";
    case level::warn:  return "WARN ";
    case level::error: return "ERROR";
    case level::fatal: return "FATAL";
    case level::off:   return "OFF  ";
  }
  return "?????";
}


} // namespace conserv::log
