export module conserv.http.server:serve_static;

import std;
import conserv;
import :listener;


namespace conserv::http::server {


/// @brief Конфигурация обработчика раздачи статических файлов.
export
struct static_files_config {
  /// @brief Имя индексного файла при запросе директории (пустая строка отключает авто-индекс).
  std::string index_file = "index.html";

  /// @brief Значение заголовка `Cache-Control` (если не пусто, добавляется в ответ).
  std::string cache_control = "public, max-age=3600";

  /// @brief Включать ли генерацию `ETag` и обработку условных запросов `If-None-Match` (`304 Not Modified`).
  bool enable_etag = false;

  /// @brief Разрешать ли скрытые файлы и директории, начинающиеся с точки `'.'` (например, `.env`, `.git`).
  bool allow_hidden = false;

  ///< Редирект на `<path>/`, если запрошена директория без завершающего `/`.
  bool redirect_trailing_slash = true;
};


/// @brief Создаёт обработчик маршрута для безопасной потоковой раздачи статических файлов из директории `root_dir`.
///
/// Регистрируется на wildcard-маршруте, например:
/// @code
/// app.get("/static/*filepath", conserv::http::server::serve_static("./public"));
/// @endcode
///
/// Поддерживает:
/// - Защиту от Path Traversal (`../`, нулевых байтов, симлинков за пределы `root_dir`);
/// - Блокировку скрытых файлов (`.git`, `.env`) по умолчанию;
/// - Автоматическую подстановку `index.html` для директорий;
/// - Определение `Content-Type` по расширению файла;
/// - Кэширование через `ETag` / `If-None-Match` (`304 Not Modified`) и `Cache-Control`;
/// - Потоковую передачу файла без загрузки целиком в память (`Content-Length` + `HEAD`).
///
/// @param root_dir Путь к корневой директории со статическими файлами.
/// @param config Дополнительные параметры раздачи (индексный файл, кэширование, скрытые файлы).
/// @return Callable-обработчик, совместимый с `router::get(...)`.
export
listener::request_handler serve_static(
  std::filesystem::path root_dir,
  static_files_config config = {}
);


} // namespace conserv::http::server