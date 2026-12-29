export module conserv.schema:yaml;

import std;
import conserv;
import conserv.io;
import :error;
import :mapping;


namespace conserv::schema::yaml {


/// @brief Настройки форматирования при сериализации в YAML.
export
struct encode_options {
  /// @brief Количество пробелов на один уровень вложенности при форматировании (по умолчанию `2`).
  std::size_t indent_size = 2;
};


/// @brief Push-сериализатор YAML 1.2 без построения промежуточного DOM.
///
/// Выполняет синхронную запись токенов с учётом отступов в память (`std::string`)
/// или в промежуточный буфер размером `k_chunk_size` (8 КБ), выполняя асинхронный
/// сброс (`flush()`) в `io::write_stream` только при заполнении чанка.
export
class writer {
public:
  /// @brief Размер выходного чанка (в байтах) перед сбросом в `io::write_stream`.
  static constexpr std::size_t k_chunk_size = 8192;

public:
  /// @brief Создаёт сериализатор для прямой синхронной записи в строку `dst`.
  explicit writer(std::string& dst, encode_options opts = {}) noexcept;

  /// @brief Создаёт потоковый сериализатор с буферизацией чанков поверх `dst`.
  explicit writer(io::write_stream& dst, encode_options opts = {}) noexcept;

  /// @brief Записывает литерал `null`.
  void write_null();

  /// @brief Записывает булево значение (`true` или `false`).
  void write_bool(bool v);

  /// @brief Записывает знаковое 64-битное целое число.
  void write_int(std::int64_t v);

  /// @brief Записывает число с плавающей точкой.
  /// @throws conserv::schema::schema_error Если значение является `NaN` или `Infinity`.
  void write_double(double v);

  /// @brief Записывает строку UTF-8: многострочный текст оформляется как литеральный блок `|`,
  ///        а неоднозначные скаляры (числовые/булевы строки, спецсимволы) автоматически заключаются в кавычки.
  void write_string(std::string_view s);

  /// @brief Начинает последовательность YAML (список элементов с префиксом `- `).
  void begin_array();

  /// @brief Завершает текущую последовательность YAML (пустая последовательность записывается как `[]`).
  /// @throws conserv::schema::schema_error При нарушении баланса вложенности контейнеров.
  void end_array();

  /// @brief Начинает отображение YAML (`key: value`).
  void begin_object();

  /// @brief Записывает имя ключа очередного поля внутри открытого отображения YAML.
  /// @throws conserv::schema::schema_error Если вызов выполнен вне отображения или ожидается значение.
  void write_key(std::string_view key);

  /// @brief Завершает текущее отображение YAML (пустое отображение записывается как `{}`).
  /// @throws conserv::schema::schema_error При нарушении баланса вложенности контейнеров или отсутствии значения после ключа.
  void end_object();

  /// @brief Возвращает `true`, если внутренний буфер достиг `k_chunk_size` и требует асинхронного сброса.
  bool needs_flush() const noexcept;

  /// @brief Асинхронно завершает документ переводом строки и отправляет накопленные байты в `io::write_stream`.
  awaitable<void> flush();

private:
  enum class scope_kind : std::uint8_t { array, object };

  struct scope_state {
    scope_kind  kind;
    std::size_t indent;
    bool        has_elements = false;
  };

  std::string& active_buffer() noexcept {
    return (str_dst_ != nullptr) ? *str_dst_ : chunk_buf_;
  }

  void before_scalar();
  void write_formatted_string(std::string_view s, std::size_t indent);

private:
  std::string*             str_dst_ = nullptr;
  io::write_stream*        stream_dst_ = nullptr;
  encode_options           opts_{};
  std::string              chunk_buf_{};
  std::vector<scope_state> stack_{};
  bool                     after_key_ = false;
  bool                     after_seq_dash_ = false;
  bool                     wrote_any_ = false;
};


/// @brief Гибридный Pull-парсер YAML 1.2 без построения промежуточного DOM.
///
/// Поддерживает вложенные отображения, последовательности `-`, комментарии `#`,
/// маркеры документа `---` / `...`, одинарные/двойные кавычки и многострочные блоки `|` и `>`.
export
class reader {
public:
  /// @brief Создаёт парсер для синхронного разбора YAML-строки в памяти.
  /// @throws conserv::schema::parse_error При обнаружении табуляции в отступах.
  explicit reader(std::string_view text);

  /// @brief Создаёт потоковый парсер поверх асинхронного `io::read_stream`.
  explicit reader(io::read_stream& stream);

  /// @brief Возвращает `true`, если данные из `io::read_stream` ещё не загружены.
  bool needs_refill() const noexcept;

  /// @brief Асинхронно вычитывает содержимое `io::read_stream` и подготавливает строки документа.
  awaitable<void> refill();

  /// @brief Возвращает тип следующего токена без его извлечения.
  token_kind peek();

  /// @brief Считывает и потребляет литерал `null` (`null`, `~` или пустое значение ключа).
  void consume_null();

  /// @brief Считывает булево значение (`true` / `false`).
  bool read_bool();

  /// @brief Считывает 64-битное целое число.
  std::int64_t read_int();

  /// @brief Считывает число с плавающей точкой (`double`).
  double read_double();

  /// @brief Считывает строку (обычный скаляр, строку в кавычках или многострочный блок `|` / `>`).
  std::string read_string();

  /// @brief Начинает чтение последовательности YAML (`- ...` или `[]`).
  void begin_array();

  /// @brief Завершает чтение текущей последовательности YAML.
  void end_array();

  /// @brief Начинает чтение отображения YAML (`key: value` или `{}`).
  void begin_object();

  /// @brief Считывает имя ключа очередного поля отображения YAML.
  std::string read_key();

  /// @brief Завершает чтение текущего отображения YAML.
  void end_object();

  /// @brief Пропускает очередное значение (скаляр, отображение или последовательность любой вложенности) за O(1) памяти.
  void skip_value();

  /// @brief Проверяет, что после корневого значения в документе не осталось лишних данных (допускается маркер `...`).
  /// @throws conserv::schema::parse_error При наличии неожиданных данных после конца документа.
  void ensure_eof();

private:
  struct line_info {
    std::size_t line_num = 1;
    std::size_t indent = 0;
    std::string content{};
    std::string raw{};
  };

  enum class frame_kind : std::uint8_t { array, object };

  struct frame_state {
    frame_kind  kind;
    std::size_t indent = 0;
    bool        expect_key = false;
    bool        pending_null_value = false;
    bool        item_ready = false;
  };

  void parse_lines_from(std::string_view text);
  void skip_empty_lines() noexcept;
  void advance_parent_sequence_if_needed();
  token_kind classify_scalar(std::string_view token) const noexcept;
  std::string parse_scalar_string(std::string_view token, std::size_t line_num) const;
  std::string parse_block_scalar(std::size_t parent_indent, bool folded);

private:
  std::string_view           mem_src_{};
  io::read_stream*           stream_src_ = nullptr;
  bool                       loaded_ = false;
  std::vector<line_info>     lines_{};
  std::size_t                idx_ = 0;
  std::vector<frame_state>   stack_{};
  std::optional<std::string> inline_scalar_{};
  std::size_t                inline_line_ = 1;
  bool                       inline_empty_array_ = false;
  bool                       inline_empty_object_ = false;
};


/// @brief Синхронно сериализует объект C++ `T` в строку YAML (0 корутин, 0 DOM).
/// @param obj Сериализуемый объект (примитив, контейнер или DTO со специализацией `descriptor<T>`).
/// @param options Настройки форматирования (размер отступа).
/// @return Строка YAML в кодировке UTF-8, завершённая символом `\n`.
export
template <typename T>
std::string encode(const T& obj, encode_options options = {}) {
  std::string out;
  out.reserve(128);
  writer w(out, options);
  serialize_sync(w, obj);
  if (!out.empty() && out.back() != '\n') {
    out.push_back('\n');
  }
  return out;
}


/// @brief Потоково сериализует объект C++ `T` в `io::write_stream` чанками по 8 КБ без промежуточного DOM.
/// @param obj Сериализуемый объект.
/// @param stream Целевой асинхронный поток записи.
/// @param options Настройки форматирования (размер отступа).
export
template <typename T>
awaitable<void> encode(const T& obj, io::write_stream& stream, encode_options options = {}) {
  writer w(stream, options);
  co_await serialize_to(w, obj);
  co_await w.flush();
}


/// @brief Синхронно десериализует YAML-строку в целевой C++ тип `T` (0 корутин, 0 DOM).
/// @tparam T Целевой тип результата.
/// @param text Входная строка YAML в кодировке UTF-8.
/// @return Восстановленный экземпляр `T`.
/// @throws conserv::schema::parse_error При синтаксической ошибке в YAML.
/// @throws conserv::schema::type_mismatch_error При несовместимости типов полей.
/// @throws conserv::schema::missing_field_error При отсутствии обязательного поля.
export
template <typename T>
T decode(std::string_view text) {
  reader r(text);
  T result = deserialize_sync<T>(r);
  r.ensure_eof();
  return result;
}


/// @brief Потоково читает YAML из `io::read_stream` и десериализует его в `T` без промежуточного DOM.
/// @tparam T Целевой тип результата.
/// @param stream Исходный асинхронный поток чтения.
/// @return Восстановленный экземпляр `T`.
export
template <typename T>
awaitable<T> decode(io::read_stream& stream) {
  reader r(stream);
  if (r.needs_refill()) {
    co_await r.refill();
  }
  T result = co_await deserialize_from<T>(r);
  r.ensure_eof();
  co_return result;
}


} // namespace conserv::schema::yaml
