export module conserv.http:body_stream;

import std;
import conserv;
import conserv.io;


namespace conserv::http {


/// @brief Пустой поток чтения HTTP-тела (0 байт).
///
/// Используется для сообщений без тела (например, `GET`, `HEAD`, `204 No Content`).
/// Всегда немедленно возвращает `0` (EOF) при попытке чтения.
export
class empty_read_stream final : public io::read_stream {
public:
  /// @brief Создаёт пустой поток чтения.
  empty_read_stream() noexcept = default;

  /// @brief Немедленно возвращает `0`, сигнализируя об отсутствии данных.
  /// @return Всегда `0`.
  awaitable<std::size_t> read(std::span<std::byte>) override {
    co_return 0;
  }

  /// @brief Проверяет, достигнут ли конец потока.
  /// @return Всегда `true`.
  bool eof() const noexcept {
    return true;
  }
};


/// @brief Поток чтения HTTP-тела фиксированной длины (`Content-Length`).
///
/// Изолирует границы тела конкретного сообщения в рамках `keep-alive` соединения:
/// читает строго `length` байт из нижележащего `io::buffered_read_stream`,
/// после чего возвращает `0` (EOF), оставляя данные следующего сообщения нетронутыми.
///
/// @note Тип не владеет нижележащим потоком (хранит ссылку) и является некопируемым (`move-only`).
export
class fixed_read_stream final : public io::read_stream {
public:
  /// @brief Создаёт поток для чтения тела заданной длины.
  /// @param reader Буферизованный поток соединения (должен оставаться валидным во время работы).
  /// @param length Ожидаемая длина тела в байтах.
  fixed_read_stream(io::buffered_read_stream& reader, std::uint64_t length) noexcept;

  fixed_read_stream(const fixed_read_stream&) = delete;
  fixed_read_stream& operator=(const fixed_read_stream&) = delete;

  /// @brief Конструктор перемещения.
  fixed_read_stream(fixed_read_stream&&) noexcept = default;

  /// @brief Оператор перемещающего присваивания.
  fixed_read_stream& operator=(fixed_read_stream&&) noexcept = default;

  /// @brief Асинхронно читает очередную порцию байт тела в пределах оставшейся длины.
  /// @param buffer Буфер для записи прочитанных данных.
  /// @return Количество прочитанных байт (`0` при достижении заявленного конца тела).
  /// @throws conserv::system_error При неожиданном закрытии соединения до получения всех `length` байт.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Проверяет, прочитаны ли все заявленные байты тела.
  /// @return `true`, если остаток байт равен нулю; иначе `false`.
  bool eof() const noexcept;

private:
  io::buffered_read_stream* reader_;
  std::uint64_t             remaining_;
};


/// @brief Обёртка над `io::read_stream`, ограничивающая максимальный объём читаемых байт.
///
/// При превышении `max_bytes` выбрасывает `conserv::length_error` (или пользовательскую ошибку).
/// Не владеет нижележащим потоком (хранит ссылку) и является некопируемым (`move-only`).
export
class bounded_read_stream final : public io::read_stream {
public:
  /// @brief Создаёт ограниченный поток чтения.
  /// @param inner Нижележащий поток чтения (должен оставаться валидным во время работы).
  /// @param max_bytes Максимально допустимое количество прочитанных байт.
  bounded_read_stream(io::read_stream& inner, std::size_t max_bytes) noexcept;

  bounded_read_stream(const bounded_read_stream&) = delete;
  bounded_read_stream& operator=(const bounded_read_stream&) = delete;

  bounded_read_stream(bounded_read_stream&&) noexcept = default;
  bounded_read_stream& operator=(bounded_read_stream&&) noexcept = default;

  /// @brief Возвращает количество байт, уже прочитанных через обёртку.
  std::size_t bytes_read() const noexcept;

  /// @brief Асинхронно читает данные из нижележащего потока с проверкой лимита `max_bytes`.
  /// @throws conserv::length_error Если суммарное число прочитанных байт превысило `max_bytes`.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

private:
  io::read_stream* inner_;
  std::size_t      max_bytes_;
  std::size_t      total_read_ = 0;
};


/// @brief Поток декодирования HTTP-тела в формате `Transfer-Encoding: chunked` (RFC 9112).
///
/// Прозрачно разбирает заголовки чанков (включая chunk-extensions), читает полезную нагрузку
/// и вычитывает секцию trailer-заголовков после финального нулевого чанка (`0\r\n`),
/// сохраняя границу следующего сообщения в `keep-alive` соединении.
///
/// @note Тип не владеет нижележащим потоком (хранит ссылку) и является некопируемым (`move-only`).
export
class chunked_read_stream final : public io::read_stream {
public:
  /// @brief Создаёт поток декодирования chunked-сообщения.
  /// @param reader Буферизованный поток соединения (должен оставаться валидным во время работы).
  /// @param max_line_size Максимально допустимая длина строки размера чанка или trailer-заголовка.
  explicit chunked_read_stream(io::buffered_read_stream& reader, std::size_t max_line_size = 4096) noexcept;

  chunked_read_stream(const chunked_read_stream&) = delete;
  chunked_read_stream& operator=(const chunked_read_stream&) = delete;

  /// @brief Конструктор перемещения.
  chunked_read_stream(chunked_read_stream&&) noexcept = default;

  /// @brief Оператор перемещающего присваивания.
  chunked_read_stream& operator=(chunked_read_stream&&) noexcept = default;

  /// @brief Асинхронно читает очередную порцию декодированных данных из чанков.
  /// @param buffer Буфер для записи декодированных байт.
  /// @return Количество прочитанных байт (`0` после получения терминального чанка и trailer-секции).
  /// @throws conserv::system_error При нарушении формата chunked-кодирования или преждевременном EOF.
  /// @throws conserv::length_error При превышении `max_line_size` в строке заголовка чанка или trailer.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Проверяет, завершено ли чтение всех чанков и trailer-секции.
  /// @return `true`, если сообщение прочитано полностью; иначе `false`.
  bool eof() const noexcept;

private:
  enum class state : std::uint8_t {
    read_size,
    read_data,
    read_data_crlf,
    read_trailers,
    done
  };

  static std::optional<std::uint64_t> parse_chunk_size_line(std::string_view line) noexcept;

private:
  io::buffered_read_stream* reader_;
  std::size_t               max_line_size_;
  std::uint64_t             remaining_ = 0;
  state                     state_ = state::read_size;
};


/// @brief Пустой поток записи HTTP-тела (отбрасывает записываемые данные).
///
/// Используется для сообщений, которые не должны передавать тело в сеть
/// (например, ответы на `HEAD`-запросы, `204 No Content` или `304 Not Modified`).
export
class empty_write_stream final : public io::write_stream {
public:
  /// @brief Создаёт пустой поток записи.
  empty_write_stream() noexcept = default;

  /// @brief Имитирует успешную запись без отправки данных в сеть.
  /// @param buffer Буфер данных.
  /// @return Размер переданного буфера `buffer.size()`.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override {
    co_return buffer.size();
  }
};


/// @brief Поток записи HTTP-тела фиксированной длины (`Content-Length`).
///
/// Гарантирует соблюдение контракта `Content-Length` в `keep-alive` соединении:
/// контролирует, чтобы в поток не было записано больше заявленного количества байт.
///
/// @note Тип не владеет нижележащим потоком (хранит ссылку) и является некопируемым (`move-only`).
export
class fixed_write_stream final : public io::write_stream {
public:
  /// @brief Создаёт поток записи тела фиксированной длины.
  /// @param writer Буферизованный поток записи (должен оставаться валидным во время работы).
  /// @param length Точное количество байт, заявленное в заголовке `Content-Length`.
  fixed_write_stream(io::buffered_write_stream& writer, std::uint64_t length) noexcept;

  fixed_write_stream(const fixed_write_stream&) = delete;
  fixed_write_stream& operator=(const fixed_write_stream&) = delete;

  /// @brief Конструктор перемещения.
  fixed_write_stream(fixed_write_stream&&) noexcept = default;

  /// @brief Оператор перемещающего присваивания.
  fixed_write_stream& operator=(fixed_write_stream&&) noexcept = default;

  /// @brief Асинхронно записывает данные в поток в пределах оставшейся длины.
  /// @param buffer Буфер данных для отправки.
  /// @return Количество фактически записанных байт.
  /// @throws conserv::system_error При попытке записать больше байт, чем осталось по `Content-Length`.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Сбрасывает буфер нижележащего потока записи в сеть.
  awaitable<void> flush() override;

  /// @brief Проверяет, записано ли всё заявленное тело целиком.
  /// @return `true`, если все `length` байт успешно переданы; иначе `false`.
  bool is_complete() const noexcept;

private:
  io::buffered_write_stream* writer_;
  std::uint64_t              remaining_;
};


/// @brief Поток кодирования HTTP-тела в формате `Transfer-Encoding: chunked` (RFC 9112).
///
/// Автоматически оборачивает каждый непустой вызов `write()` в формат `<hex_size>\r\n<данные>\r\n`.
/// Для корректного завершения сообщения в `keep-alive` соединении необходимо вызвать `finish()`.
///
/// @note Тип не владеет нижележащим потоком (хранит ссылку) и является некопируемым (`move-only`).
export
class chunked_write_stream final : public io::write_stream {
public:
  /// @brief Создаёт поток кодирования chunked-сообщения.
  /// @param writer Буферизованный поток записи (должен оставаться валидным во время работы).
  explicit chunked_write_stream(io::buffered_write_stream& writer) noexcept;

  chunked_write_stream(const chunked_write_stream&) = delete;
  chunked_write_stream& operator=(const chunked_write_stream&) = delete;

  /// @brief Конструктор перемещения.
  chunked_write_stream(chunked_write_stream&&) noexcept = default;

  /// @brief Оператор перемещающего присваивания.
  chunked_write_stream& operator=(chunked_write_stream&&) noexcept = default;

  /// @brief Асинхронно записывает очередной чанк данных в поток.
  ///
  /// Вызовы с пустым буфером (`buffer.empty()`) игнорируются, чтобы преждевременно
  /// не отправить терминальный чанк `0\r\n\r\n`.
  ///
  /// @param buffer Буфер данных чанка.
  /// @return Количество записанных байт полезной нагрузки (`buffer.size()`).
  /// @throws conserv::system_error При попытке записи после вызова `finish()` или ошибке записи.
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Сбрасывает записанные чанки из буфера в нижележащий транспорт.
  awaitable<void> flush() override;

  /// @brief Отправляет завершающий нулевой чанк (`0\r\n\r\n`) и сбрасывает буфер записи (`flush`).
  ///
  /// Повторный вызов на уже завершённом потоке безопасен и ничего не делает.
  ///
  /// @throws conserv::system_error При ошибке отправки или сброса буфера.
  awaitable<void> finish();

private:
  io::buffered_write_stream* writer_;
  bool                       finished_ = false;
};


} // namespace conserv::http