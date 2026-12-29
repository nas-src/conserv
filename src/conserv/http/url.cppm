export module conserv.http:url;

import std;
import conserv;
import :query;


namespace conserv::http {


/// @brief Невладеющее представление разобранного URL или HTTP request-target (zero-copy).
///
/// Разбирает строку на стандартные компоненты RFC 3986 (`scheme`, `userinfo`, `host`,
/// `port`, `path`, `query`, `fragment`) без копирования строковых буферов.
/// Поддерживает как полные URI (`"http://localhost:8080/items?page=1#top"`),
/// так и относительные пути HTTP-запросов (`"/items?page=1"`).
///
/// @warning Исходная строка, переданная в `parse()`, должна оставаться валидной
/// и неизменной в течение всего времени жизни объекта `url_view`.
export
class url_view {
public:
  /// @brief Разбирает строку URL или относительный путь HTTP-запроса.
  /// @param raw_url Исходная строка URL.
  /// @return Экземпляр `url_view` с представлениями компонентов.
  /// @throws conserv::invalid_argument Если синтаксис URL некорректен (например, невалидный порт или схема).
  static url_view parse(std::string_view raw_url);

public:
  /// @brief Создаёт пустое представление URL.
  url_view() noexcept = default;

  /// @brief Возвращает схему (например, `"http"`, `"https"`, `"ws"`), либо пустую строку для относительного URL.
  std::string_view scheme() const noexcept;

  /// @brief Возвращает информацию о пользователе из authority (часть до `'@'`), если присутствует.
  std::string_view userinfo() const noexcept;

  /// @brief Возвращает имя хоста или IP-адрес (без квадратных скобок для IPv6).
  std::string_view host() const noexcept;

  /// @brief Возвращает явно указанный номер порта, либо `std::nullopt`, если порт не задан.
  std::optional<std::uint16_t> port() const noexcept;

  /// @brief Возвращает компонент пути (например, `"/api/v1/users"`).
  std::string_view path() const noexcept;

  /// @brief Возвращает невладеющее представление параметров запроса (`query_view`).
  const query_view& query() const noexcept;

  /// @brief Возвращает фрагмент URL (часть после `'#'`), если присутствует.
  std::string_view fragment() const noexcept;

  /// @brief Проверяет, является ли URL относительным (отсутствует схема).
  bool is_relative() const noexcept;

private:
  std::string_view             scheme_{};
  std::string_view             userinfo_{};
  std::string_view             host_{};
  std::optional<std::uint16_t> port_{};
  std::string_view             path_{};
  query_view                   query_{};
  std::string_view             fragment_{};
};


/// @brief Владеющий контейнер URL с поддержкой модификации и сериализации.
///
/// Предназначен для конструирования исходящих URL в HTTP-клиенте, модификации
/// маршрутов и сохранения разобранного URL за пределами времени жизни сетевого буфера.
///
/// @code
/// conserv::http::url u;
/// u.set_scheme("http")
///  .set_host("127.0.0.1")
///  .set_port(8080)
///  .set_path("/api/search");
/// u.query().set("q", "c++23").set("limit", "10");
///
/// std::string built = u.to_string(); // "http://127.0.0.1:8080/api/search?q=c++23&limit=10"
/// @endcode
export
class url {
public:
  /// @brief Выполняет percent-кодирование компонента URI по RFC 3986.
  ///
  /// Незарезервированные символы (`A-Z`, `a-z`, `0-9`, `-`, `_`, `.`, `~`) остаются без изменений,
  /// остальные байты кодируются в виде `%XX` (в верхнем регистре).
  ///
  /// @param input Исходная строка для кодирования.
  /// @param space_as_plus Если `true`, пробел `' '` кодируется как `'+'` (удобно для query-параметров), иначе как `"%20"`.
  /// @return Закодированная строка.
  static std::string encode(std::string_view input, bool space_as_plus = false);

  /// @brief Выполняет percent-декодирование строки URI.
  /// @param encoded Входная percent-кодированная строка.
  /// @param plus_as_space Если `true`, символ `'+'` преобразуется в пробел `' '`.
  /// @return Декодированная строка либо `std::nullopt`, если встречена некорректная последовательность `%XX`.
  static std::optional<std::string> decode(std::string_view encoded, bool plus_as_space = false);

  /// @brief Выполняет percent-декодирование строки URI и дописывает результат в конец `out`.
  ///
  /// Не очищает `out` перед записью, что позволяет декодировать несколько компонентов подряд
  /// в один предварительно зарезервированный буфер (`out.reserve(...)`) без реаллокаций.
  ///
  /// @param encoded Входная percent-кодированная строка.
  /// @param out Целевой буфер, в конец которого дописывается декодированный результат.
  /// @param plus_as_space Если `true`, символ `'+'` преобразуется в пробел `' '`.
  /// @return `true` при успешном декодировании; `false`, если встречена некорректная последовательность `%XX`.
  static bool decode_to(std::string_view encoded, std::string& out, bool plus_as_space = false);

  /// @brief Проверяет, содержит ли строка символы, требующие percent-декодирования (`'%'` или `'+'`).
  ///
  /// @param str Проверяемая строка компонента URI.
  /// @param plus_as_space Если `true`, символ `'+'` также считается требующим декодирования в пробел `' '`
  ///                      (используется для параметров `query` и `application/x-www-form-urlencoded`).
  /// @return `true`, если в строке присутствует `'%'` (или `'+'` при `plus_as_space == true`); иначе `false`.
  static bool needs_decode(std::string_view str, bool plus_as_space = false) noexcept;

public:
  /// @brief Создаёт пустой владеющий URL.
  url() = default;

  /// @brief Материализует владеющий URL из невладеющего представления `url_view`.
  /// @param view Исходное невладеющее представление URL.
  explicit url(const url_view& view);

  /// @brief Разбирает строку и сразу создаёт владеющий экземпляр `url`.
  /// @param raw_url Исходная строка URL.
  /// @throws conserv::invalid_argument Если синтаксис URL некорректен.
  explicit url(std::string_view raw_url);

  url(const url&) = default;
  url& operator=(const url&) = default;

  url(url&&) noexcept = default;
  url& operator=(url&&) noexcept = default;

  /// @brief Возвращает схему URL (например, `"http"`).
  std::string_view scheme() const noexcept;

  /// @brief Возвращает информацию о пользователе (`userinfo`).
  std::string_view userinfo() const noexcept;

  /// @brief Возвращает хост.
  std::string_view host() const noexcept;

  /// @brief Возвращает явно заданный порт, либо `std::nullopt`.
  std::optional<std::uint16_t> port() const noexcept;

  /// @brief Возвращает порт с учётом стандартного порта схемы (`80` для `"http"`, `443` для `"https"`).
  /// @return Явно заданный порт или порт по умолчанию для схемы, либо `std::nullopt`.
  std::optional<std::uint16_t> effective_port() const noexcept;

  /// @brief Возвращает путь URL.
  std::string_view path() const noexcept;

  /// @brief Возвращает константную ссылку на владеющий контейнер параметров `http::query`.
  const http::query& query() const noexcept;

  /// @brief Возвращает изменяемую ссылку на контейнер параметров `http::query`.
  http::query& query() noexcept;

  /// @brief Возвращает фрагмент URL.
  std::string_view fragment() const noexcept;

  /// @brief Устанавливает схему (например, `"http"` или `"https"`).
  url& set_scheme(std::string_view scheme);

  /// @brief Устанавливает `userinfo`.
  url& set_userinfo(std::string_view userinfo);

  /// @brief Устанавливает хост.
  url& set_host(std::string_view host);

  /// @brief Устанавливает номер порта (`std::nullopt` — сбросить явный порт).
  url& set_port(std::optional<std::uint16_t> port) noexcept;

  /// @brief Устанавливает путь URL.
  url& set_path(std::string_view path);

  /// @brief Устанавливает фрагмент URL.
  url& set_fragment(std::string_view fragment);

  /// @brief Собирает полный строковый URL (включая сериализованные `query` и `fragment`).
  /// @return Готовая строка URL.
  std::string to_string() const;

  /// @brief Формирует строку HTTP request-target (`path` + `?query`, без схемы, хоста и фрагмента).
  ///
  /// Если `path` пуст, подставляется `"/"` согласно RFC 9112.
  /// @return Строка вида `"/api/items?page=1"`.
  std::string request_target() const;

private:
  std::string                  scheme_{};
  std::string                  userinfo_{};
  std::string                  host_{};
  std::optional<std::uint16_t> port_{};
  std::string                  path_{};
  http::query                  query_{};
  std::string                  fragment_{};
};


} // namespace conserv::http


/// @brief Специализация `std::formatter` для форматирования `conserv::http::url`.
export template <>
struct std::formatter<conserv::http::url> {
  constexpr auto parse(std::format_parse_context& ctx) {
    return ctx.begin();
  }

  template <typename FormatContext>
  auto format(const conserv::http::url& u, FormatContext& ctx) const {
    return std::format_to(ctx.out(), "{}", u.to_string());
  }
};
