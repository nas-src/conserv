export module conserv.log:record;

import std;
import :level;


namespace conserv::log {


/// @brief Сформированная запись лога, передаваемая в фоновый поток и в приёмники `sink`.
export
struct log_record {
  std::chrono::system_clock::time_point timestamp;         ///< Временная метка создания записи (UTC).
  level                                 lvl = level::info; ///< Уровень важности сообщения.
  std::string                           logger_name;       ///< Имя логгера подсистемы (пустое для корневого).
  std::string                           message;           ///< Отформатированный текст сообщения.
  std::source_location                  location;          ///< Координаты места вызова в исходном коде.
  std::thread::id                       thread_id;         ///< Идентификатор потока, породившего запись.
};


/// @brief Форматирует запись `log_record` в читаемую текстовую строку
///        (`2026-12-26T21:56:00.123Z [INFO ] [logger] (file:line) message`).
/// @param rec Запись лога для форматирования.
/// @param with_colors Выделять ли уровень важности ANSI-цветами.
/// @param with_location Включать ли имя файла и номер строки `(file:line)`.
/// @return Готовая строка журнала без завершающего перевода строки.
export
std::string format_record_text(
  const log_record& rec,
  bool with_colors = false,
  bool with_location = false
);


} // namespace conserv::log
