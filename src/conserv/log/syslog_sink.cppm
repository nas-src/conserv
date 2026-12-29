export module conserv.log:syslog_sink;

import std;
import :sink;


namespace conserv::log {


/// @brief Настройки системного Syslog-приёмника (`openlog` / `syslog`).
export
struct syslog_sink_options {
  /// @brief Идентификатор приложения (`ident`), добавляемый к каждой записи в системном журнале.
  std::string ident = "conserv";

  /// @brief Код категории источника (`LOG_USER`, `LOG_DAEMON`, `LOG_LOCAL0`..`LOG_LOCAL7`).
  int facility = 1 << 3;

  /// @brief Включать ли идентификатор процесса (`LOG_PID`) в записи системного журнала.
  bool include_pid = true;

  /// @brief Включать ли координаты исходного кода (`file:line`) в сообщения журнала.
  bool include_location = false;
};


/// @brief Приёмник логов для системного демона Syslog (POSIX / macOS / Linux).
///
/// Открывает соединение с системным журналом через `openlog` при создании
/// и закрывает его через `closelog` при разрушении. На Windows является безопасной заглушкой.
export
class syslog_sink final : public sink {
public:
  /// @brief Инициализирует соединение с системным демоном Syslog с параметрами `opts`.
  /// @param opts Параметры идентификатора, категории и включения PID.
  explicit syslog_sink(syslog_sink_options opts = {});

  /// @brief Закрывает дескриптор системного журнала (`closelog`).
  ~syslog_sink() override;

  /// @brief Отправляет батч записей лога в системный журнал через `syslog(...)`.
  /// @param batch Срез записей, накопленных фоновым потоком.
  void write_batch(std::span<const log_record> batch) override;

  /// @brief Пустая операция сброса (системный демон обрабатывает сообщения без пользовательской буферизации).
  void flush() override;

private:
  syslog_sink_options opts_{};
};


/// @brief Создаёт системный Syslog-приёмник в виде `std::shared_ptr<sink>`.
/// @param opts Настройки Syslog-приёмника.
/// @return Указатель на созданный экземпляр `syslog_sink`.
export
inline std::shared_ptr<sink> make_syslog_sink(syslog_sink_options opts = {}) {
  return std::make_shared<syslog_sink>(std::move(opts));
}


} // namespace conserv::log
