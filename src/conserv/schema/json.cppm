export module conserv.schema:json;

import std;
import conserv;
import conserv.io;
import :error;
import :mapping;


namespace conserv::schema::json {


/// @brief Настройки форматирования при сериализации в JSON.
export
struct encode_options {
  /// @brief Включает многострочное форматирование с переводами строк и отступами.
  bool pretty = false;

  /// @brief Количество пробелов на один уровень вложенности при `pretty == true`.
  std::size_t indent_size = 2;
};


/// @brief Push-сериализатор JSON (RFC 8259).
///
/// Выполняет синхронную запись токенов в память (`std::string`) или в промежуточный
/// буфер размером `k_chunk_size` (8 КБ), выполняя асинхронный сброс (`flush()`)
/// в `io::write_stream` только при заполнении чанка.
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

  /// @brief Записывает строку UTF-8 с экранированием спецсимволов согласно RFC 8259.
  void write_string(std::string_view s);

  /// @brief Открывает JSON-массив (`[`).
  void begin_array();

  /// @brief Закрывает текущий JSON-массив (`]`).
  /// @throws conserv::schema::schema_error При нарушении баланса вложенности контейнеров.
  void end_array();

  /// @brief Открывает JSON-объект (`{`).
  void begin_object();

  /// @brief Записывает имя ключа очередного поля внутри открытого JSON-объекта.
  /// @throws conserv::schema::schema_error Если вызов выполнен вне объекта или ожидается значение.
  void write_key(std::string_view key);

  /// @brief Закрывает текущий JSON-объект (`}`).
  /// @throws conserv::schema::schema_error При нарушении баланса вложенности контейнеров или отсутствии значения после ключа.
  void end_object();

  /// @brief Возвращает `true`, если внутренний буфер достиг `k_chunk_size` и требует асинхронного сброса.
  bool needs_flush() const noexcept;

  /// @brief Асинхронно отправляет накопленные в буфере байты в целевой `io::write_stream`.
  awaitable<void> flush();

private:
  enum class scope_kind : std::uint8_t { array, object };

  struct scope_state {
    scope_kind kind;
    bool       has_elements = false;
  };

  std::string& active_buffer() noexcept {
    return (str_dst_ != nullptr) ? *str_dst_ : chunk_buf_;
  }

  void before_value();
  void write_indent(std::size_t depth);

private:
  std::string*             str_dst_ = nullptr;
  io::write_stream*        stream_dst_ = nullptr;
  encode_options           opts_{};
  std::string              chunk_buf_{};
  std::vector<scope_state> stack_{};
  bool                     expecting_value_after_key_ = false;
};


/// @brief Гибридный Pull-парсер JSON (RFC 8259) без построения промежуточного DOM.
///
/// Разбирает токены синхронно из `std::string_view` или скользящего буфера поверх `io::read_stream`,
/// подгружая очередные чанки по `k_read_chunk_size` (8 КБ) по мере необходимости.
export
class reader {
public:
  /// @brief Размер чанка чтения из `io::read_stream` за одну операцию `read()`.
  static constexpr std::size_t k_read_chunk_size = 8192;

  /// @brief Минимальный остаток непрочитанных байт в буфере, ниже которого требуется `refill()`.
  static constexpr std::size_t k_refill_threshold = 4096;

public:
  /// @brief Создаёт парсер для синхронного разбора строки в памяти.
  explicit reader(std::string_view text) noexcept;

  /// @brief Создаёт потоковый парсер поверх асинхронного `io::read_stream`.
  explicit reader(io::read_stream& stream) noexcept;

  /// @brief Проверяет, нужно ли догрузить данные из потока перед чтением следующего токена.
  bool needs_refill() const noexcept;

  /// @brief Асинхронно догружает очередной чанк данных из `io::read_stream` в скользящий буфер.
  awaitable<void> refill();

  /// @brief Возвращает тип следующего токена без его извлечения из потока.
  token_kind peek();

  /// @brief Считывает и потребляет литерал `null`.
  void consume_null();

  /// @brief Считывает булево значение (`true` / `false`).
  bool read_bool();

  /// @brief Считывает 64-битное целое число.
  /// @throws conserv::schema::type_mismatch_error Если число имеет дробную часть или экспоненту.
  std::int64_t read_int();

  /// @brief Считывает число с плавающей точкой (`double`).
  double read_double();

  /// @brief Считывает строку UTF-8 с декодированием escape-последовательностей и суррогатных пар UTF-16 (`\uXXXX`).
  std::string read_string();

  /// @brief Считывает открывающую скобку массива `[`.
  void begin_array();

  /// @brief Считывает закрывающую скобку массива `]`.
  void end_array();

  /// @brief Считывает открывающую фигурную скобку объекта `{`.
  void begin_object();

  /// @brief Считывает строковый ключ очередного поля объекта и разделитель `:`.
  std::string read_key();

  /// @brief Считывает закрывающую фигурную скобку объекта `}`.
  void end_object();

  /// @brief Пропускает очередное значение (скаляр, объект или массив любой вложенности) за O(1) памяти.
  void skip_value();

  /// @brief Проверяет, что после корневого значения в документе остались только пробельные символы.
  /// @throws conserv::schema::parse_error Если обнаружены лишние символы после конца JSON-документа.
  void ensure_eof();

private:
  enum class container_kind : std::uint8_t { array, object };

  struct container_state {
    container_kind kind;
    bool           first = true;
    bool           expect_key = false;
  };

  std::string_view src() const noexcept {
    return (stream_src_ == nullptr) ? mem_src_ : std::string_view{buf_};
  }

  bool eof() const noexcept { return pos_ >= src().size(); }
  char peek_char() const;
  char advance_char();
  [[noreturn]] void fail(std::string_view msg) const;
  void skip_ws() noexcept;
  void consume_value_prefix();
  std::uint16_t parse_hex4();
  std::string parse_string_literal();
  std::string scan_number_token(bool& out_is_float);

private:
  std::string_view             mem_src_{};
  io::read_stream*             stream_src_ = nullptr;
  std::string                  buf_{};
  std::size_t                  pos_ = 0;
  bool                         stream_eof_ = false;
  std::size_t                  line_ = 1;
  std::size_t                  col_ = 1;
  std::vector<container_state> stack_{};
};


/// @brief Синхронно сериализует объект C++ `T` в строку JSON (0 корутин, 0 DOM).
/// @param obj Сериализуемый объект (примитив, контейнер или DTO со специализацией `descriptor<T>`).
/// @param options Настройки форматирования (`compact` или `pretty`).
/// @return Строка JSON в кодировке UTF-8.
export
template <typename T>
std::string encode(const T& obj, encode_options options = {}) {
  std::string out;
  out.reserve(128);
  writer w(out, options);
  serialize_sync(w, obj);
  return out;
}


/// @brief Потоково сериализует объект C++ `T` в `io::write_stream` чанками по 8 КБ без промежуточного DOM.
/// @param obj Сериализуемый объект.
/// @param stream Целевой асинхронный поток записи.
/// @param options Настройки форматирования (`compact` или `pretty`).
export
template <typename T>
awaitable<void> encode(const T& obj, io::write_stream& stream, encode_options options = {}) {
  writer w(stream, options);
  co_await serialize_to(w, obj);
  co_await w.flush();
}


/// @brief Синхронно десериализует JSON-строку в целевой C++ тип `T` (0 корутин, 0 DOM).
/// @tparam T Целевой тип результата.
/// @param text Входная строка JSON в кодировке UTF-8.
/// @return Восстановленный экземпляр `T`.
/// @throws conserv::schema::parse_error При синтаксической ошибке в JSON.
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


/// @brief Потоково читает JSON из `io::read_stream` чанками по 8 КБ и десериализует его в `T` без промежуточного DOM.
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
  if (r.needs_refill()) {
    co_await r.refill();
  }
  r.ensure_eof();
  co_return result;
}


} // namespace conserv::schema::json
