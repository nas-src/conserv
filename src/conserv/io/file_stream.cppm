export module conserv.io:file_stream;

import std;
import conserv;
import :stream;


namespace conserv::io {


/// @brief Кроссплатформенный асинхронный файловый поток на базе `std::fstream`.
///
/// Реализует интерфейс `rw_stream` и выносит блокирующие дисковые операции
/// в глобальный пул потоков (`conserv::thread_pool_executor::global()`),
/// не блокируя рабочие потоки `event_loop`.
/// Экземпляр `file_stream` не поддерживает конкурентные операции из нескольких
/// корутин одновременно (например, параллельные `read()` и `write()` или `seek()`).
/// При необходимости доступа из разных задач используйте `conserv::mutex`.
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///
/// @code
/// auto file = co_await conserv::io::file_stream::open(
///   "data.bin",
///   std::ios::in | std::ios::out | std::ios::binary
/// );
/// co_await file.write_all(bytes);
/// file.seek(0, std::ios::beg);
/// @endcode
export
class file_stream : public rw_stream {
public:
  /// @brief Асинхронно открывает или создаёт файл по указанному пути.
  ///
  /// Флаг `std::ios::binary` добавляется автоматически. Поведение при отсутствии файла
  /// соответствует стандартному `std::fstream`: для создания нового файла передайте
  /// `std::ios::out` (без `std::ios::in`) либо добавьте `std::ios::trunc` / `std::ios::app`.
  ///
  /// @param path Путь к файлу в файловой системе.
  /// @param mode Режим открытия `std::ios::openmode` (по умолчанию `std::ios::in | std::ios::out`).
  /// @return Открытый экземпляр `file_stream`.
  /// @throws conserv::system_error При ошибке открытия или создания файла.
  static awaitable<file_stream> open(
    const std::filesystem::path& path,
    std::ios::openmode mode = std::ios::in | std::ios::out
  );

public:
  /// @brief Создаёт пустой (неоткрытый) файловый поток.
  file_stream() noexcept = default;

  /// @brief Закрывает файл и освобождает ресурсы.
  ~file_stream() override = default;

  file_stream(const file_stream&) = delete;
  file_stream& operator=(const file_stream&) = delete;

  /// @brief Конструктор перемещения.
  file_stream(file_stream&&) noexcept = default;

  /// @brief Оператор перемещающего присваивания.
  file_stream& operator=(file_stream&&) noexcept = default;

  /// @brief Проверяет, открыт ли файл.
  /// @return `true`, если файл открыт; иначе `false`.
  bool is_open() const noexcept;

  /// @brief Принудительно закрывает файл до разрушения объекта.
  void close() noexcept;

  /// @brief Асинхронно читает данные из файла в буфер с текущей позиции.
  /// @param buffer Буфер для записи прочитанных байт.
  /// @return Количество фактически прочитанных байт (`0` при достижении конца файла / EOF).
  /// @throws conserv::system_error Если поток закрыт или произошла ошибка чтения.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Асинхронно записывает данные из буфера в файл с текущей позиции.
  /// @param buffer Буфер данных для записи.
  /// @return Количество фактически записанных байт.
  /// @throws conserv::system_error Если поток закрыт или произошла ошибка записи.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Перемещает указатель текущей позиции в файле.
  /// @param offset Смещение в байтах.
  /// @param dir Точка отсчёта (`std::ios::beg`, `std::ios::cur` или `std::ios::end`).
  /// @return Новая абсолютная позиция в байтах от начала файла.
  /// @throws conserv::system_error Если поток закрыт или позиционирование не удалось.
  std::uint64_t seek(std::int64_t offset, std::ios::seekdir dir = std::ios::beg);

  /// @brief Возвращает текущую позицию указателя в файле.
  /// @return Позиция в байтах от начала файла.
  /// @throws conserv::system_error Если поток закрыт или не удалось определить позицию.
  std::uint64_t tell();

  /// @brief Возвращает текущий размер файла в байтах.
  /// @return Размер файла в байтах.
  /// @throws conserv::system_error Если поток закрыт или не удалось определить размер.
  std::uint64_t size();

  /// @brief Асинхронно сбрасывает буферы потока на диск (`flush`).
  /// @throws conserv::system_error Если поток закрыт или сброс буферов завершился с ошибкой.
  awaitable<void> flush() override;

private:
  explicit file_stream(std::fstream stream) noexcept;

private:
  std::fstream stream_;
};


} // namespace conserv::io