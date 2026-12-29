export module conserv.io:stream;

import std;
import conserv;


namespace conserv::io {


/// @brief Базовый интерфейс асинхронного потока чтения байт.
///
/// Предоставляет полиморфную абстракцию для источников данных (сокетов, файлов,
/// каналов и буферизованных обёрток).
export
class read_stream {
public:
  virtual ~read_stream() = default;

  /// @brief Асинхронно читает доступные данные в переданный буфер.
  /// @param buffer Буфер для записи прочитанных байт.
  /// @return Количество фактически прочитанных байт (`0` означает достижение конца потока / EOF).
  virtual awaitable<std::size_t> read(std::span<std::byte> buffer) = 0;

  /// @brief Асинхронно читает строго `buffer.size()` байт до полного заполнения буфера.
  ///
  /// Вызывает `read()` в цикле до тех пор, пока не будут получены все запрошенные байты.
  ///
  /// @param buffer Буфер, который должен быть заполнен целиком.
  /// @throws conserv::system_error При неожиданном достижении конца потока (EOF) до заполнения буфера или ошибке чтения.
  awaitable<void> read_exact(std::span<std::byte> buffer);
};


/// @brief Базовый интерфейс асинхронного потока записи байт.
///
/// Предоставляет полиморфную абстракцию для приёмников данных.
export
class write_stream {
public:
  virtual ~write_stream() = default;

  /// @brief Асинхронно записывает часть или все данные из буфера в поток.
  /// @param buffer Буфер данных для отправки.
  /// @return Количество фактически записанных байт (может быть меньше `buffer.size()`).
  virtual awaitable<std::size_t> write(std::span<const std::byte> buffer) = 0;

  /// @brief Сбрасывает внутренние буферы потока в нижележащий транспорт.
  virtual awaitable<void> flush();

  /// @brief Асинхронно записывает все данные из буфера целиком.
  ///
  /// Вызывает `write()` в цикле до полной отправки всех байт из `buffer`.
  ///
  /// @param buffer Буфер данных, который должен быть записан полностью.
  /// @throws conserv::system_error При разрыве соединения (запись 0 байт) или ошибке отправки.
  awaitable<void> write_all(std::span<const std::byte> buffer);
};


/// @brief Двунаправленный асинхронный поток, поддерживающий одновременное чтение и запись.
export
class rw_stream : public read_stream, public write_stream {

};


/// @brief Копирует все данные из `src` в `dst` до достижения конца потока (`EOF`),
///        используя предоставленный промежуточный буфер.
///
/// @param src Исходный поток чтения.
/// @param dst Целевой поток записи.
/// @param buffer Промежуточный буфер для перекачки данных (не должен быть пустым).
/// @return Общее количество скопированных байт.
/// @throws conserv::invalid_argument Если `buffer` пуст.
/// @throws Любое исключение, выброшенное методами `src.read()` или `dst.write_all()`.
export
awaitable<std::uint64_t> copy(read_stream& src, write_stream& dst, std::span<std::byte> buffer);


/// @brief Копирует все данные из `src` в `dst` до достижения конца потока (`EOF`).
///
/// Использует внутренний стековый буфер размером 16 КБ.
///
/// @param src Исходный поток чтения.
/// @param dst Целевой поток записи.
/// @return Общее количество скопированных байт.
export
awaitable<std::uint64_t> copy(read_stream& src, write_stream& dst);


/// @brief Копирует не более `max_bytes` байт из `src` в `dst` (или меньше, если `src` достиг `EOF` раньше).
///
/// @param src Исходный поток чтения.
/// @param dst Целевой поток записи.
/// @param max_bytes Максимальное количество байт для копирования.
/// @return Фактическое количество скопированных байт (`<= max_bytes`).
export
awaitable<std::uint64_t> copy_n(read_stream& src, write_stream& dst, std::uint64_t max_bytes);


} // namespace conserv::io