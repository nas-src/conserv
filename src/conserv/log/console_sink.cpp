module;

#include <cstdio>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

module conserv.log;

import std;
import :level;
import :record;
import :console_sink;


namespace conserv::log {
namespace {


bool is_stream_tty(std::FILE* fp) noexcept {
#if defined(_WIN32)
  return _isatty(_fileno(fp)) != 0;
#else
  return ::isatty(::fileno(fp)) != 0;
#endif
}


} // namespace


console_sink::console_sink(console_sink_options opts) noexcept
  : opts_(std::move(opts))
  , stdout_is_tty_(is_stream_tty(stdout))
  , stderr_is_tty_(is_stream_tty(stderr)) {
}


void console_sink::write_batch(std::span<const log_record> batch) {
  std::string out_buf;
  std::string err_buf;
  out_buf.reserve(batch.size() * 128);

  for (const auto& rec : batch) {
    const bool to_err = opts_.error_to_stderr && (rec.lvl >= level::warn);
    const bool use_colors = opts_.colors && (to_err ? stderr_is_tty_ : stdout_is_tty_);
    const bool show_loc = opts_.include_location && (rec.lvl >= level::error);

    std::string line = format_record_text(rec, use_colors, show_loc);
    line.push_back('\n');

    if (to_err) {
      err_buf.append(line);
    } else {
      out_buf.append(line);
    }
  }

  if (!out_buf.empty()) {
    std::fwrite(out_buf.data(), 1, out_buf.size(), stdout);
  }
  if (!err_buf.empty()) {
    std::fwrite(err_buf.data(), 1, err_buf.size(), stderr);
  }
}


void console_sink::flush() {
  std::fflush(stdout);
  std::fflush(stderr);
}


} // namespace conserv::log
