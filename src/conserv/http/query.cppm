export module conserv.http:query;

import std;


namespace conserv::http {


/// @brief Представляет отдельный параметр строки запроса URL (имя и значение).
///
/// По умолчанию хранит невладеющие представления (`std::string_view`) имени и значения
/// без копирования памяти. При включённом режиме `decode = true` автоматически выполняет
/// percent-декодирование (включая замену `'+'` на пробел) только для тех компонентов,
/// которые действительно содержат управляющие символы (`'%'` или `'+'`).
export
class query_param {
public:
  /// @brief Конструирует пустой параметр запроса.
  query_param() = default;

  /// @brief Конструирует параметр запроса из строковых представлений имени и значения.
  /// @param name Имя параметра запроса.
  /// @param value Значение параметра запроса.
  /// @param decode Если `true`, выполняет percent-декодирование `name` и `value` (с заменой `'+'` на `' '`).
  /// @throws conserv::invalid_argument Если `decode == true` и встречена некорректная последовательность `%XX`.
  query_param(std::string_view name, std::string_view value, bool decode = false);

  /// @brief Возвращает имя параметра запроса (декодированное, если `decode == true`).
  /// @return Представление имени параметра.
  std::string_view name() const noexcept;

  /// @brief Возвращает значение параметра запроса (декодированное, если `decode == true`).
  /// @return Представление значения параметра.
  std::string_view value() const noexcept;

  /// @brief Возвращает копию параметра, владеющую собственными строками имени и значения.
  query_param to_owned() const &;

  /// @brief Преобразует временный параметр во владеющий (перемещая уже выделенные буферы при наличии).
  query_param to_owned() &&;

private:
  std::string_view name_;
  std::string_view value_;
  std::string      owned_name_;
  std::string      owned_value_;
};


/// @brief Контейнер параметров строки запроса URL только для чтения.
///
/// Разбирает строку параметров запроса с сохранением zero-copy представлений
/// для недекодированных параметров и опциональным percent-декодированием.
/// Внутренний массив параметров отсортирован по длине имени и лексикографически
/// с учётом регистра символов.
///
/// @warning Исходная строка, переданная в `parse()`, должна оставаться валидной
/// и неизменной в течение всего времени жизни объекта `query_view` (так как
/// недекодированные параметры ссылаются непосредственно на её буфер).
///
/// @code
/// auto q = conserv::http::query_view::parse("page=2&tag=cpp&tag=async");
/// if (auto page = q.value("page")) {
///   std::println("Page: {}", *page);
/// }
/// @endcode
export
class query_view {
public:
  /// @brief Разбирает строку параметров запроса (без начального символа `'?'`).
  ///
  /// Пустые сегменты (например, при двойном разделителе `&&`) пропускаются.
  /// Параметры без знака `'='` (например, `"debug"`) сохраняются с пустым значением `""`.
  ///
  /// @param raw_query Строка параметров запроса вида `"key1=val1&key2=val2"`.
  /// @param decode Если `true`, выполняет percent-декодирование имён и значений параметров.
  /// @return Экземпляр `query_view` с распарсенными параметрами.
  /// @throws conserv::invalid_argument Если `decode == true` и в параметрах встречена некорректная последовательность `%XX`.
  static query_view parse(std::string_view raw_query, bool decode = false);

public:
  /// @brief Создаёт пустое представление параметров запроса.
  query_view() = default;

  /// @brief Возвращает срез всех распарсенных параметров.
  /// @return Непрерывный диапазон `query_param` в отсортированном порядке.
  std::span<const query_param> params() const noexcept;

  /// @brief Возвращает все вхождения параметра с указанным именем (с учётом регистра).
  ///
  /// Полезно для повторяющихся параметров (например, `?tag=a&tag=b`).
  ///
  /// @param name Имя параметра запроса.
  /// @return Срез совпадающих параметров `query_param` (относительный порядок дубликатов не гарантируется).
  std::span<const query_param> params(std::string_view name) const noexcept;

  /// @brief Возвращает значение первого найденного параметра по имени (с учётом регистра).
  /// @param name Имя параметра запроса.
  /// @return Значение параметра или `std::nullopt`, если параметр отсутствует.
  std::optional<std::string_view> value(std::string_view name) const noexcept;

private:
  std::vector<query_param> params_;
};


/// @brief Владеющий контейнер параметров строки запроса URL с поддержкой модификации.
///
/// Предназначен для формирования параметров исходящих HTTP-запросов клиента
/// и сохранения параметров за пределами времени жизни буфера входящего запроса.
/// Повторяющиеся имена параметров автоматически дедуплицируются во внутреннем хранилище.
///
/// @code
/// conserv::http::query q;
/// q.set("page", "1")
///  .set("limit", "20")
///  .append("filter", "active");
/// @endcode
export
class query {
public:
  /// @brief Создаёт пустой контейнер параметров запроса.
  query() = default;

  /// @brief Конструирует контейнер из списка пар `{имя, значение}`.
  /// @param init Список инициализации с именами и значениями параметров.
  query(std::initializer_list<std::pair<std::string_view, std::string_view>> init);

  /// @brief Материализует владеющий контейнер из невладеющего представления `query_view`.
  ///
  /// Копирует все имена и значения параметров во внутреннее хранилище,
  /// позволяя безопасно освободить исходный буфер строки запроса.
  ///
  /// @param view Исходное невладеющее представление параметров.
  explicit query(const query_view& view);

  /// @brief Возвращает срез всех параметров запроса.
  /// @return Непрерывный диапазон `query_param` в отсортированном порядке.
  std::span<const query_param> params() const noexcept;

  /// @brief Возвращает все вхождения параметра с указанным именем (с учётом регистра).
  /// @param name Имя параметра запроса.
  /// @return Срез совпадающих параметров `query_param`.
  std::span<const query_param> params(std::string_view name) const noexcept;

  /// @brief Возвращает значение первого найденного параметра по имени (с учётом регистра).
  /// @param name Имя параметра запроса.
  /// @return Значение параметра или `std::nullopt`, если параметр отсутствует.
  std::optional<std::string_view> value(std::string_view name) const noexcept;

  /// @brief Устанавливает значение параметра, перезаписывая существующие вхождения.
  ///
  /// Если параметр с таким именем уже присутствовал (включая дубликаты), оставляет
  /// ровно одну запись с новым значением `value`.
  ///
  /// @param name Имя параметра запроса.
  /// @param value Новое значение параметра.
  /// @return Ссылка на `*this` для цепочки вызовов.
  query& set(std::string_view name, std::string_view value);

  /// @brief Добавляет новое вхождение параметра, сохраняя существующие.
  ///
  /// Новое значение помещается после уже имеющихся значений этого же параметра.
  ///
  /// @param name Имя параметра запроса.
  /// @param value Значение параметра.
  /// @return Ссылка на `*this` для цепочки вызовов.
  query& append(std::string_view name, std::string_view value);

  /// @brief Удаляет все вхождения параметра с указанным именем (с учётом регистра).
  /// @param name Имя параметра запроса.
  /// @return Ссылка на `*this` для цепочки вызовов.
  query& erase(std::string_view name);

  /// @brief Удаляет все параметры и освобождает внутренние буферы строк.
  /// @return Ссылка на `*this` для цепочки вызовов.
  query& clear() noexcept;

private:
  std::vector<query_param> owned_params_;
};


} // namespace conserv::http
