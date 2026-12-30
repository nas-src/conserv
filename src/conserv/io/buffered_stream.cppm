export module conserv.io:buffered_stream;

import std;
import conserv;
import :stream;


namespace conserv::io {


/// @brief Буферизованный поток чтения поверх произвольного `read_stream`.
///
/// Уменьшает количество системных вызовов за счёт чтения данных блоками во внутренний
/// буфер, а также предоставляет методы просмотра и потребления данных из буфера.
///
/// @note Тип не владеет нижележащим потоком (хранит ссылку) и является некопируемым.
///       Операции над перемещённым или созданным по умолчанию объектом без привязанного
///       нижележащего потока выбрасывают `conserv::logic_error`.
export
class buffered_read_stream : public read_stream {
public:
  static constexpr std::size_t default_buffer_size = 8 * 1024;

public:
  /// @brief Создаёт пустой объект `buffered_read_stream`.
  buffered_read_stream() = default;

  /// @brief Создаёт буферизованный поток чтения.
  /// @param inner Нижележащий поток чтения (должен оставаться валидным во время работы).
  /// @param capacity Размер внутреннего буфера в байтах.
  explicit buffered_read_stream(read_stream& inner, std::size_t capacity = default_buffer_size);

  ~buffered_read_stream() override = default;

  buffered_read_stream(const buffered_read_stream&) = delete;
  buffered_read_stream& operator=(const buffered_read_stream&) = delete;

  buffered_read_stream(buffered_read_stream&& rhs) noexcept;
  buffered_read_stream& operator=(buffered_read_stream&& rhs) noexcept;

  /// @brief Читает данные в буфер (сначала из внутреннего буфера, при его пустоте — из `inner`).
  /// @param buffer Буфер назначения.
  /// @return Количество прочитанных байт (`0` при достижении EOF).
  awaitable<std::size_t> read(std::span<std::byte> buffer) override;

  /// @brief Возвращает срез непрочитанных байт, находящихся сейчас во внутреннем буфере.
  /// @throws conserv::logic_error Если поток не привязан к нижележащему потоку.
  std::span<const std::byte> buffered() const;

  /// @brief Возвращает количество непрочитанных байт во внутреннем буфере.
  /// @throws conserv::logic_error Если поток не привязан к нижележащему потоку.
  std::size_t available() const;

  /// @brief Помечает первые `n` байт во внутреннем буфере как прочитанные.
  /// @param n Количество потребляемых байт (не должно превышать `available()`).
  /// @throws conserv::logic_error Если поток не привязан к нижележащему потоку.
  void consume(std::size_t n);

  /// @brief Дочитывает данные из `inner` во внутренний буфер.
  ///
  /// Сдвигает непрочитанный хвост в начало буфера, если свободного места в конце не осталось.
  /// Если буфер полностью заполнен непрочитанными данными (`available() == capacity`),
  /// выбрасывает `std::length_error`.
  ///
  /// @return Количество новых байт, прочитанных из `inner` (`0` при EOF).
  /// @throws conserv::length_error Если буфер полностью заполнен непрочитанными данными (`available() == capacity`).
  awaitable<std::size_t> fill();

  /// @brief Читает данные из потока до появления заданного разделителя (включительно).
  ///
  /// Возвращаемый срез указывает непосредственно на внутренний буфер и остаётся
  /// валидным до следующего вызова `consume()`, `fill()`, `read()` или `read_until()`.
  /// После разбора данных вызывающий код должен вызвать `consume(result.size())`.
  ///
  /// @param delimiter Искомая последовательность байт (например, `"\r\n\r\n"`).
  /// @param max_bytes Максимальный допустимый объём данных до разделителя.
  /// @return Срез байт от начала буфера до конца разделителя включительно,
  ///         либо пустой срез, если достигнут EOF до нахождения разделителя.
  /// @note При необходимости внутренний буфер автоматически расширяется (не более `max_bytes`).
  /// @throws conserv::length_error Если разделитель не найден в пределах `max_bytes`.
  awaitable<std::span<const std::byte>> read_until(
    std::span<const std::byte> delimiter,
    std::size_t max_bytes = std::numeric_limits<std::size_t>::max()
  );

  /// @brief Удобная перегрузка `read_until` для строкового разделителя.
  /// @param delimiter Искомая строка-разделитель.
  /// @param max_bytes Максимальный допустимый объём данных до разделителя.
  /// @return Строковое представление данных до конца разделителя включительно или пустой срез при EOF.
  /// @note При необходимости внутренний буфер автоматически расширяется (не более `max_bytes`).
  /// @throws conserv::length_error Если разделитель не найден в пределах `max_bytes`.
  awaitable<std::string_view> read_until(
    std::string_view delimiter,
    std::size_t max_bytes = std::numeric_limits<std::size_t>::max()
  );

private:
  void ensure_attached() const;
  void compact();

private:
  read_stream*           inner_ = nullptr;
  std::vector<std::byte> buffer_;
  std::size_t            head_ = 0;
  std::size_t            tail_ = 0;
};


/// @brief Буферизованный поток записи поверх произвольного `write_stream`.
///
/// Накапливает мелкие записи в памяти и отправляет их одним системным вызовом
/// при заполнении буфера или явном вызове `flush()`.
///
/// @warning Перед уничтожением объекта необходимо вызвать `co_await flush()`,
///          иначе не отправленные данные в буфере будут потеряны.
///
/// @note Операции над перемещённым или созданным по умолчанию объектом без привязанного
///       нижележащего потока выбрасывают `conserv::logic_error`.
export
class buffered_write_stream : public write_stream {
public:
  static constexpr std::size_t default_buffer_size = 8 * 1024;

public:
  /// @brief Создаёт пустой объект `buffered_write_stream`.
  buffered_write_stream() = default;

  /// @brief Создаёт буферизованный поток записи.
  /// @param inner Нижележащий поток записи (должен оставаться валидным во время работы).
  /// @param capacity Размер внутреннего буфера в байтах.
  explicit buffered_write_stream(write_stream& inner, std::size_t capacity = default_buffer_size);

  ~buffered_write_stream() override = default;

  buffered_write_stream(const buffered_write_stream&) = delete;
  buffered_write_stream& operator=(const buffered_write_stream&) = delete;

  buffered_write_stream(buffered_write_stream&& rhs) noexcept;
  buffered_write_stream& operator=(buffered_write_stream&& rhs) noexcept;

  /// @brief Записывает данные в буфер (при заполнении автоматически сбрасывает в `inner`).
  /// @param buffer Буфер исходных данных.
  /// @return Количество принятых байт (всегда равно `buffer.size()`).
  awaitable<std::size_t> write(std::span<const std::byte> buffer) override;

  /// @brief Асинхронно отправляет все накопленные в буфере данные в `inner`.
  awaitable<void> flush() override;

  /// @brief Возвращает количество не отправленных байт в буфере.
  /// @throws conserv::logic_error Если поток не привязан к нижележащему потоку.
  std::size_t pending() const;

private:
  void ensure_attached() const;

private:
  write_stream*          inner_ = nullptr;
  std::vector<std::byte> buffer_;
  std::size_t            size_ = 0;
};


} // namespace conserv::io