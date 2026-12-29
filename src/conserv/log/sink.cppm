export module conserv.log:sink;

import std;
import :level;
import :record;


namespace conserv::log {


/// @brief Базовый интерфейс приёмника логов.
///
/// Все методы `sink` вызываются строго последовательно из выделенного фонового потока,
/// поэтому реализациям не требуется внутренняя синхронизация мьютексами.
export
class sink {
public:
  virtual ~sink() = default;

  /// @brief Записывает батч накопленных записей лога.
  /// @param batch Срез записей, накопленных фоновым потоком за один цикл.
  virtual void write_batch(std::span<const log_record> batch) = 0;

  /// @brief Принудительно сбрасывает внутренние буферы приёмника на диск или в системный поток.
  virtual void flush() = 0;
};


/// @brief Пользовательский приёмник поверх произвольного callback (удобен для юнит-тестов и метрик).
export
class callback_sink final : public sink {
public:
  /// @brief Тип функции-обработчика одной записи лога.
  using callback_type = std::function<void(const log_record&)>;

  /// @brief Создаёт приёмник с заданным обработчиком `cb`.
  /// @param cb Функция, вызываемая фоновым потоком для каждой записи батча.
  explicit callback_sink(callback_type cb) noexcept;

  /// @brief Передаёт каждую запись из `batch` в пользовательский обработчик `cb_`.
  void write_batch(std::span<const log_record> batch) override;

  /// @brief Пустая операция сброса буфера
  void flush() override {}

private:
  callback_type cb_;
};


/// @brief Создаёт пользовательский приёмник поверх callback в виде `std::shared_ptr<sink>`.
/// @param cb Обработчик записей лога.
/// @return Указатель на созданный экземпляр `callback_sink`.
export
inline std::shared_ptr<sink> make_callback_sink(callback_sink::callback_type cb) {
  return std::make_shared<callback_sink>(std::move(cb));
}


inline callback_sink::callback_sink(callback_type cb) noexcept
  : cb_(std::move(cb)) {
}


inline void callback_sink::write_batch(std::span<const log_record> batch) {
  if (!cb_) {
    return;
  }
  for (const auto& rec : batch) {
    cb_(rec);
  }
}


} // namespace conserv::log
