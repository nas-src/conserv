module conserv.log;

import std;
import conserv;
import :record;
import :file_sink;


namespace conserv::log {


file_sink::file_sink(file_sink_options opts)
  : opts_(std::move(opts)) {
  if (opts_.path.empty()) {
    throw invalid_argument("file_sink requires a non-empty file path");
  }
  open_file();
}


file_sink::~file_sink() {
  if (stream_.is_open()) {
    stream_.flush();
    stream_.close();
  }
}


void file_sink::open_file() {
  std::error_code ec;
  if (opts_.path.has_parent_path()) {
    std::filesystem::create_directories(opts_.path.parent_path(), ec);
  }

  stream_.open(opts_.path, std::ios::binary | std::ios::app);
  if (!stream_.is_open()) {
    throw system_error(std::errc::io_error, "failed to open log file: " + opts_.path.string());
  }

  const auto sz = std::filesystem::file_size(opts_.path, ec);
  current_size_ = ec ? 0 : sz;
}


void file_sink::rotate() {
  if (stream_.is_open()) {
    stream_.flush();
    stream_.close();
  }

  std::error_code ec;
  if (opts_.max_files == 0) {
    std::filesystem::remove(opts_.path, ec);
    open_file();
    return;
  }

  // Удаляем самый старый архив app.log.N
  const auto oldest = std::filesystem::path(std::format("{}.{}", opts_.path.string(), opts_.max_files));
  std::filesystem::remove(oldest, ec);

  // Сдвигаем app.log.(i-1) -> app.log.i
  for (std::size_t i = opts_.max_files; i > 1; --i) {
    const auto src = std::filesystem::path(std::format("{}.{}", opts_.path.string(), i - 1));
    const auto dst = std::filesystem::path(std::format("{}.{}", opts_.path.string(), i));
    if (std::filesystem::exists(src, ec)) {
      std::filesystem::rename(src, dst, ec);
    }
  }

  // Текущий app.log -> app.log.1
  const auto first_archive = std::filesystem::path(std::format("{}.1", opts_.path.string()));
  if (std::filesystem::exists(opts_.path, ec)) {
    std::filesystem::rename(opts_.path, first_archive, ec);
  }

  open_file();
}


void file_sink::write_batch(std::span<const log_record> batch) {
  if (!stream_.is_open()) {
    return;
  }

  for (const auto& rec : batch) {
    std::string line = format_record_text(rec, false, opts_.include_location);
    line.push_back('\n');

    if (opts_.max_file_size > 0 && current_size_ > 0 &&
        (current_size_ + line.size() > opts_.max_file_size)) {
      rotate();
    }

    stream_.write(line.data(), static_cast<std::streamsize>(line.size()));
    current_size_ += line.size();
  }
}


void file_sink::flush() {
  if (stream_.is_open()) {
    stream_.flush();
  }
}


} // namespace conserv::log
