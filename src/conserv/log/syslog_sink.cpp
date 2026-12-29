module;

#if !defined(_WIN32)
#include <syslog.h>
#endif

module conserv.log;

import std;
import :level;
import :record;
import :syslog_sink;


namespace conserv::log {
namespace {


#if !defined(_WIN32)
int to_posix_priority(level lvl) noexcept {
  switch (lvl) {
  case level::trace:
  case level::debug: return LOG_DEBUG;
  case level::info:  return LOG_INFO;
  case level::warn:  return LOG_WARNING;
  case level::error: return LOG_ERR;
  case level::fatal: return LOG_CRIT;
  case level::off:   return LOG_DEBUG;
  }
  return LOG_INFO;
}
#endif


} // namespace


syslog_sink::syslog_sink(syslog_sink_options opts)
  : opts_(std::move(opts)) {
#if !defined(_WIN32)
  const int option = (opts_.include_pid ? LOG_PID : 0) | LOG_NDELAY;
  ::openlog(opts_.ident.c_str(), option, opts_.facility);
#endif
}


syslog_sink::~syslog_sink() {
#if !defined(_WIN32)
  ::closelog();
#endif
}


void syslog_sink::write_batch(std::span<const log_record> batch) {
#if !defined(_WIN32)
  for (const auto& rec : batch) {
    if (rec.logger_name.empty()) {
      ::syslog(to_posix_priority(rec.lvl), "%s", rec.message.c_str());
    } else {
      std::string body;
      body.reserve(rec.logger_name.size() + rec.message.size() + 3);
      body.push_back('[');
      body.append(rec.logger_name);
      body.append("] ");
      body.append(rec.message);
      ::syslog(to_posix_priority(rec.lvl), "%s", body.c_str());
    }
  }
#else
  (void)batch;
#endif
}


void syslog_sink::flush() {

}


} // namespace conserv::log
