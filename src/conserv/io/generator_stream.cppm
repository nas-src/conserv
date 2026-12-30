export module conserv.io:generator_stream;

import std;
import conserv;
import :stream;


namespace conserv::io {


/// @brief Адаптер асинхронного корутинного генератора `conserv::generator<Chunk>` к интерфейсу `io::read_stream`.
///
/// Позволяет использовать корутины с `co_yield` в качестве потокового источника байтов
/// для HTTP-запросов, ответов сервера (chunked / SSE) и любых операций потокового копирования.
/// Внутри поддерживает буферизацию текущего чанка: если потребитель запрашивает меньше байт,
/// чем размер очередного элемента генератора, остаток отдаётся при последующих вызовах `read()`.
/// Пустые чанки, возвращённые генератором, автоматически пропускаются до получения данных или `EOF`.
///
/// @tparam Chunk Тип элемента генератора (должен быть непрерывным диапазоном элементов,
///               приводимым к `std::span<const std::byte>` через `std::as_bytes`,
///               например `std::string` или `std::vector<std::byte>`).
///
/// @note Тип является некопируемым, но поддерживающим перемещение (`move-only`).
///
/// @code
/// conserv::generator<std::string> make_chunks() {
///   co_yield "hello ";
///   co_await conserv::sleep(std::chrono::milliseconds{5});
///   co_yield "world";
/// }
///
/// conserv::io::generator_stream stream(make_chunks());
/// auto text = co_await stream.read_all_string();
/// @endcode
export
template <typename Chunk>
requires requires(const Chunk& c) { std::as_bytes(std::span{c}); }
class generator_stream : public io::read_stream {
public:
  /// @brief Создаёт поток чтения поверх асинхронного генератора `gen`.
  /// @param gen Экземпляр `conserv::generator<Chunk>` (перемещается внутрь потока).
  explicit generator_stream(generator<Chunk> gen) noexcept
    : gen_(std::move(gen)) {
  }

  generator_stream(const generator_stream&) = delete;
  generator_stream& operator=(const generator_stream&) = delete;

  /// @brief Конструктор перемещения.
  generator_stream(generator_stream&& rhs) noexcept = default;

  /// @brief Оператор перемещающего присваивания.
  generator_stream& operator=(generator_stream&& rhs) noexcept = default;

  /// @brief Считывает очередную порцию байтов из генератора в предоставленный буфер `buffer`.
  /// @param buffer Целевой буфер для записи прочитанных данных.
  /// @return Количество прочитанных байт (`> 0`), либо `0`, если генератор исчерпан (`EOF`)
  ///         или передан пустой буфер.
  /// @throws Любое исключение, выброшенное внутри корутины генератора.
  awaitable<std::size_t> read(std::span<std::byte> buffer) override {
    if (buffer.empty() || eof_) {
      co_return 0;
    }

    while (true) {
      if (current_chunk_.has_value()) {
        const auto bytes = std::as_bytes(std::span{*current_chunk_});
        if (offset_ < bytes.size()) {
          const auto available = bytes.subspan(offset_);
          const std::size_t to_copy = std::min(buffer.size(), available.size());
          std::ranges::copy(available.first(to_copy), buffer.begin());
          offset_ += to_copy;

          if (offset_ == bytes.size()) {
            current_chunk_.reset();
            offset_ = 0;
          }

          co_return to_copy;
        }
        current_chunk_.reset();
        offset_ = 0;
      }

      auto next_item = co_await gen_.next();
      if (!next_item.has_value()) {
        eof_ = true;
        co_return 0;
      }

      current_chunk_ = std::move(*next_item);
      offset_ = 0;
    }
  }

private:
  generator<Chunk>     gen_;
  std::optional<Chunk> current_chunk_;
  std::size_t          offset_ = 0;
  bool                 eof_    = false;
};


} // namespace conserv::io