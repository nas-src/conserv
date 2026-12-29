export module conserv.log:file_sink;

import std;
import :sink;


namespace conserv::log {


/// @brief Настройки файлового приёмника с ротацией по размеру.
export
struct file_sink_options {
  /// @brief Путь к основному файлу журнала (родительские директории создаются автоматически).
  std::filesystem::path path;

  /// @brief Максимальный размер файла в байтах перед выполнением ротации (`0` — без ограничений).
  std::uint64_t max_file_size = 16 * 1024 * 1024;

  /// @brief Максимальное количество хранимых архивных файлов (`app.log.1` .. `app.log.N`).
  std::size_t max_files = 5;

  /// @brief Включать ли имя файла и номер строки (`file:line`) в каждую запись журнала.
  bool include_location = true;
};


/// @brief Приёмник логов для записи в файл с автоматической ротацией по размеру.
///
/// При достижении порога `max_file_size` текущий файл закрывается и переименовывается
/// по схеме `path` -> `path.1` -> ... -> `path.N`, после чего открывается новый активный файл.
export
class file_sink final : public sink {
public:
  /// @brief Открывает файл журнала (создавая недостающие директории) и считывает его текущий размер.
  /// @param opts Параметры пути, лимита размера и глубины ротации.
  /// @throws conserv::invalid_argument Если `opts.path` пустой.
  /// @throws conserv::system_error Если не удалось открыть файл для записи.
  explicit file_sink(file_sink_options opts);

  /// @brief Сбрасывает остаток буфера и закрывает файловый поток.
  ~file_sink() override;

  /// @brief Форматирует и записывает батч записей лога в файл, выполняя ротацию при превышении `max_file_size`.
  /// @param batch Срез записей, накопленных фоновым потоком.
  void write_batch(std::span<const log_record> batch) override;

  /// @brief Принудительно сбрасывает буфер файлового потока на диск.
  void flush() override;

private:
  void open_file();
  void rotate();

private:
  file_sink_options opts_{};
  std::ofstream     stream_{};
  std::uint64_t     current_size_ = 0;
};


/// @brief Создаёт файловый приёмник с ротацией по размеру в виде `std::shared_ptr<sink>`.
/// @param opts Настройки файлового приёмника.
/// @return Указатель на созданный экземпляр `file_sink`.
export
inline std::shared_ptr<sink> make_file_sink(file_sink_options opts) {
  return std::make_shared<file_sink>(std::move(opts));
}


} // namespace conserv::log
