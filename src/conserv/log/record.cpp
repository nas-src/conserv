module conserv.log;

import std;
import :level;
import :record;


namespace conserv::log {
namespace {


std::string_view level_ansi_color(level lvl) noexcept {
  switch (lvl) {
  case level::trace: return "\033[90m";    // Темно-серый
  case level::debug: return "\033[36m";    // Голубой
  case level::info:  return "\033[32m";    // Зеленый
  case level::warn:  return "\033[33m";    // Желтый
  case level::error: return "\033[31m";    // Красный
  case level::fatal: return "\033[1;31m";  // Жирный красный
  case level::off:   return "";
  }
  return "";
}


std::string_view basename_only(std::string_view full_path) noexcept {
  const auto slash = full_path.find_last_of("/\\");
  return (slash == std::string_view::npos) ? full_path : full_path.substr(slash + 1);
}


} // namespace


std::string format_record_text(const log_record& rec, bool with_colors, bool with_location) {
  using namespace std::chrono;

  std::string out;
  out.reserve(96 + rec.logger_name.size() + rec.message.size());

  const auto ts_ms = floor<milliseconds>(rec.timestamp);
  std::format_to(std::back_inserter(out), "{:%FT%TZ} [", ts_ms);

  if (with_colors) {
    out.append(level_ansi_color(rec.lvl));
    out.append(level_name(rec.lvl));
    out.append("\033[0m");
  } else {
    out.append(level_name(rec.lvl));
  }
  out.push_back(']');

  if (!rec.logger_name.empty()) {
    out.append(" [");
    out.append(rec.logger_name);
    out.push_back(']');
  }

  if (with_location && rec.location.line() != 0) {
    std::format_to(
      std::back_inserter(out),
      " ({}:{})",
      basename_only(rec.location.file_name()),
      rec.location.line()
    );
  }

  if (!rec.message.empty()) {
    out.push_back(' ');
    out.append(rec.message);
  }

  return out;
}


} // namespace conserv::log
