export module conserv.http:headers;

import std;


namespace conserv::http {


/// @brief Перечисление стандартных HTTP-заголовков.
///
/// Позволяет обращаться к часто используемым заголовкам без динамических аллокаций
/// и с защитой от опечаток на этапе компиляции.
export
enum class known_header : std::uint8_t {
  accept = 0,          ///< Accept
  accept_charset,      ///< Accept-Charset
  accept_encoding,     ///< Accept-Encoding
  accept_language,     ///< Accept-Language
  accept_ranges,       ///< Accept-Ranges
  age,                 ///< Age
  allow,               ///< Allow
  authorization,       ///< Authorization
  cache_control,       ///< Cache-Control
  connection,          ///< Connection
  content_disposition, ///< Content-Disposition
  content_encoding,    ///< Content-Encoding
  content_language,    ///< Content-Language
  content_length,      ///< Content-Length
  content_location,    ///< Content-Location
  content_md5,         ///< Content-MD5
  content_range,       ///< Content-Range
  content_type,        ///< Content-Type
  cookie,              ///< Cookie
  date,                ///< Date
  etag,                ///< ETag
  expect,              ///< Expect
  expires,             ///< Expires
  from,                ///< From
  host,                ///< Host
  if_none_match,       ///< If-None-Match
  last_modified,       ///< Last-Modified
  location,            ///< Location
  pragma,              ///< Pragma
  range,               ///< Range
  retry_after,         ///< Retry-After
  server,              ///< Server
  set_cookie,          ///< Set-Cookie
  transfer_encoding,   ///< Transfer-Encoding
  user_agent,          ///< User-Agent
  www_authenticate,    ///< WWW-Authenticate

  count_
};


/// @brief Представляет отдельное поле HTTP-заголовка (имя и значение).
///
/// Инкапсулирует невладеющие представления (`std::string_view`) имени и значения,
/// а также опциональный идентификатор стандартного заголовка `known_header`.
///
/// @note Тип является легковесным значением (`value type`) и не владеет памятью строк.
export
class header_field {
public:
  /// @brief Конструирует пустое поле заголовка.
  header_field() = default;

  /// @brief Конструирует поле заголовка из строковых представлений имени и значения.
  ///
  /// Автоматически распознаёт стандартные заголовки `known_header` без учёта регистра.
  ///
  /// @param name Имя HTTP-заголовка.
  /// @param value Значение HTTP-заголовка.
  header_field(std::string_view name, std::string_view value) noexcept;

  /// @brief Конструирует поле заголовка по известному идентификатору и значению.
  ///
  /// В качестве строкового имени устанавливается каноническое представление
  /// заголовка (например, `"Content-Type"`).
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @param value Значение HTTP-заголовка.
  header_field(known_header known, std::string_view value) noexcept;

  /// @brief Возвращает идентификатор стандартного заголовка, если он распознан.
  /// @return Значение `known_header` или `std::nullopt` для нестандартных заголовков.
  std::optional<known_header> known() const noexcept;

  /// @brief Возвращает строковое имя заголовка.
  /// @return Представление имени заголовка.
  std::string_view name() const noexcept;

  /// @brief Возвращает строковое значение заголовка.
  /// @return Представление значения заголовка.
  std::string_view value() const noexcept;

  /// @brief Проверяет, содержит ли значение заголовка указанный токен в списке через запятую (без учёта регистра).
  ///
  /// Пробельные символы вокруг элементов списка автоматически обрезаются согласно RFC 9110.
  /// Например, для `"gzip, chunked"` вызов `contains_token("chunked")` вернёт `true`.
  ///
  /// @param token Искомый токен.
  /// @return `true`, если токен найден в значении заголовка; иначе `false`.
  bool contains_token(std::string_view token) const noexcept;

  /// @brief Возвращает копию заголовка, владеющую собственными строками имени и значения.
  header_field to_owned() const &;

  /// @brief Преобразует временный заголовок во владеющий (перемещая уже выделенные буферы при наличии).
  header_field to_owned() &&;

private:
  std::optional<known_header> known_;
  std::string_view            name_;
  std::string_view            value_;
  std::string                 owned_name_;
  std::string                 owned_value_;
};


/// @brief Невладеющий контейнер HTTP-заголовков только для чтения (zero-copy).
///
/// Хранит представления (`std::string_view`), ссылающиеся непосредственно на исходный
/// сетевой буфер. Внутренний массив полей отсортирован по длине имени и лексикографически
/// (без учёта регистра).
///
/// @warning Исходный буфер, переданный в `parse`, должен оставаться валидным
/// и неизменным в течение всего времени жизни объекта `headers_view`.
///
/// @code
/// if (auto view = conserv::http::headers_view::parse(buffer)) {
///   if (auto host = view->value(conserv::http::known_header::host)) {
///     std::println("Host: {}", *host);
///   }
/// }
/// @endcode
export
class headers_view {
public:
  /// @brief Выполняет разбор секции HTTP/1.1 заголовков из буфера байт.
  ///
  /// Разбор выполняется до первой пустой строки (`\r\n\r\n`) или до конца буфера.
  /// Начальные и конечные пробельные символы (пробел и табуляция) вокруг значений
  /// автоматически обрезаются согласно RFC 9110.
  ///
  /// @param buffer Буфер байт, содержащий текстовое представление заголовков.
  /// @return Экземпляр `headers_view` при успешном разборе или `std::nullopt`
  ///         при нарушении синтаксиса (отсутствие `:`, пустое имя, пробел перед `:`)
  static std::optional<headers_view> parse(std::span<const std::byte> buffer);

public:
  /// @brief Создаёт пустое представление заголовков.
  headers_view() = default;

  /// @brief Возвращает срез всех распарсенных заголовков.
  /// @return Непрерывный диапазон `header_field` в отсортированном порядке.
  std::span<const header_field> fields() const noexcept;

  /// @brief Возвращает все вхождения указанного стандартного заголовка.
  ///
  /// Полезно для заголовков, допускающих множественные значения (например, `Set-Cookie`).
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @return Срез совпадающих полей `header_field` (относительный порядок дубликатов не гарантируется).
  std::span<const header_field> fields(known_header known) const noexcept;

  /// @brief Возвращает все вхождения заголовка с указанным именем (без учёта регистра).
  ///
  /// @param name Имя HTTP-заголовка.
  /// @return Срез совпадающих полей `header_field` (относительный порядок дубликатов не гарантируется).
  std::span<const header_field> fields(std::string_view name) const noexcept;

  /// @brief Возвращает указатель на первое найденное поле стандартного заголовка.
  /// @param known Идентификатор стандартного заголовка.
  /// @return Указатель на `header_field` (валиден в течение времени жизни `headers_view`)
  ///         или `nullptr`, если заголовок отсутствует.
  const header_field* field(known_header known) const noexcept;

  /// @brief Возвращает указатель на первое найденное поле заголовка по имени (без учёта регистра).
  /// @param name Имя HTTP-заголовка.
  /// @return Указатель на `header_field` (валиден в течение времени жизни `headers_view`)
  ///         или `nullptr`, если заголовок отсутствует.
  const header_field* field(std::string_view name) const noexcept;

  /// @brief Возвращает значение первого найденного стандартного заголовка.
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @return Значение заголовка или `std::nullopt`, если заголовок отсутствует.
  std::optional<std::string_view> value(known_header known) const noexcept;

  /// @brief Возвращает значение первого найденного заголовка по имени (без учёта регистра).
  ///
  /// @param name Имя HTTP-заголовка.
  /// @return Значение заголовка или `std::nullopt`, если заголовок отсутствует.
  std::optional<std::string_view> value(std::string_view name) const noexcept;

protected:
  std::vector<header_field> fields_;
};


/// @brief Владеющий контейнер HTTP-заголовков с поддержкой модификации.
///
/// Предназначен для формирования исходящих HTTP-запросов клиента и ответов сервера,
/// а также для сохранения заголовков за пределами времени жизни сетевого буфера.
///
/// @code
/// conserv::http::headers h{
///     {"Host", "example.com"},
///     {"Content-Type", "application/json"}
/// };
/// h.append(conserv::http::known_header::set_cookie, "session=abc; HttpOnly");
/// @endcode
export
class headers {
public:
  /// @brief Создаёт пустой контейнер заголовков.
  headers() = default;

  /// @brief Конструирует контейнер из списка пар `{имя, значение}`.
  /// @param init Список инициализации с именами и значениями заголовков.
  headers(std::initializer_list<std::pair<std::string_view, std::string_view>> init);

  /// @brief Материализует владеющий контейнер из невладеющего представления `headers_view`.
  ///
  /// Копирует все значения заголовков и нестандартные имена во внутреннее хранилище,
  /// позволяя безопасно освободить исходный сетевой буфер.
  ///
  /// @param view Исходное невладеющее представление заголовков.
  headers(const headers_view& view);

  /// @brief Возвращает срез всех распарсенных заголовков.
  /// @return Непрерывный диапазон `header_field` в отсортированном порядке.
  std::span<const header_field> fields() const noexcept;

  /// @brief Возвращает все вхождения указанного стандартного заголовка.
  ///
  /// Полезно для заголовков, допускающих множественные значения (например, `Set-Cookie`).
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @return Срез совпадающих полей `header_field` (относительный порядок дубликатов не гарантируется).
  std::span<const header_field> fields(known_header known) const noexcept;

  /// @brief Возвращает все вхождения заголовка с указанным именем (без учёта регистра).
  ///
  /// @param name Имя HTTP-заголовка.
  /// @return Срез совпадающих полей `header_field` (относительный порядок дубликатов не гарантируется).
  std::span<const header_field> fields(std::string_view name) const noexcept;

  /// @brief Возвращает указатель на первое найденное поле стандартного заголовка.
  /// @param known Идентификатор стандартного заголовка.
  /// @return Указатель на `header_field` (валиден до следующей модификации `headers`)
  ///         или `nullptr`, если заголовок отсутствует.
  const header_field* field(known_header known) const noexcept;

  /// @brief Возвращает указатель на первое найденное поле заголовка по имени (без учёта регистра).
  /// @param name Имя HTTP-заголовка.
  /// @return Указатель на `header_field` (валиден до следующей модификации `headers`)
  ///         или `nullptr`, если заголовок отсутствует.
  const header_field* field(std::string_view name) const noexcept;

  /// @brief Возвращает значение первого найденного стандартного заголовка.
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @return Значение заголовка или `std::nullopt`, если заголовок отсутствует.
  std::optional<std::string_view> value(known_header known) const noexcept;

  /// @brief Возвращает значение первого найденного заголовка по имени (без учёта регистра).
  ///
  /// @param name Имя HTTP-заголовка.
  /// @return Значение заголовка или `std::nullopt`, если заголовок отсутствует.
  std::optional<std::string_view> value(std::string_view name) const noexcept;

  /// @brief Устанавливает значение стандартного заголовка, перезаписывая существующие.
  ///
  /// Если заголовок уже присутствовал (включая дубликаты), оставляет ровно одну запись
  /// с новым значением value.
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @param value Новое значение заголовка.
  /// @return Ссылка на `*this` для цепочки вызовов.
  headers& set(known_header known, std::string_view value);

  /// @brief Устанавливает значение заголовка по имени, перезаписывая существующие.
  ///
  /// Поиск выполняется без учёта регистра. Если заголовок уже присутствовал
  /// (включая дубликаты), оставляет ровно одну запись с новым значением value.
  ///
  /// @param name Имя HTTP-заголовка.
  /// @param value Новое значение заголовка.
  /// @return Ссылка на `*this` для цепочки вызовов
  headers& set(std::string_view name, std::string_view value);

  /// @brief Добавляет новое вхождение стандартного заголовка, сохраняя существующие.
  ///
  /// Используется для заголовков, допускающих множественные значения (например, Set-Cookie).
  /// Новое значение помещается после уже имеющихся значений этого же заголовка.
  ///
  /// @param known Идентификатор стандартного заголовка.
  /// @param value Значение заголовка.
  /// @return Ссылка на `*this` для цепочки вызовов.
  headers& append(known_header known, std::string_view value);

  /// @brief Добавляет новое вхождение заголовка по имени, сохраняя существующие.
  /// @param name Имя HTTP-заголовка.
  /// @param value Значение заголовка.
  /// @return Ссылка на `*this` для цепочки вызовов.
  headers& append(std::string_view name, std::string_view value);

  /// @brief Удаляет все вхождения указанного стандартного заголовка.
  /// @param known Идентификатор стандартного заголовка.
  /// @return Ссылка на `*this` для цепочки вызовов.
  headers& erase(known_header known);

  /// @brief Удаляет все вхождения заголовка с указанным именем (без учёта регистра).
  /// @param name Имя HTTP-заголовка.
  /// @return Ссылка на `*this` для цепочки вызовов.
  headers& erase(std::string_view name);

  /// @brief Удаляет все заголовки и освобождает внутренние буферы строк.
  /// @return Ссылка на `*this` для цепочки вызовов.
  headers& clear() noexcept;

private:
  std::vector<header_field> owned_fields_;
};


} // namespace conserv::http
