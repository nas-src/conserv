module conserv.io;

import std;
import conserv;
import :file_stream;


namespace conserv::io {


file_stream::file_stream(std::fstream stream) noexcept
  : stream_(std::move(stream)) {
}


awaitable<file_stream> file_stream::open(const std::filesystem::path& path, std::ios::openmode mode) {
  const std::ios::openmode effective_mode = mode | std::ios::binary;

  std::fstream opened = co_await thread_pool_executor::global().submit(
    [path, effective_mode]() -> std::fstream {
      std::fstream fs(path, effective_mode);
      if (!fs.is_open()) {
        throw system_error(
          std::errc::no_such_file_or_directory,
          "failed to open file: " + path.string()
        );
      }

      return fs;
    }
  );

  co_return file_stream(std::move(opened));
}


bool file_stream::is_open() const noexcept {
  return stream_.is_open();
}


void file_stream::close() noexcept {
  if (stream_.is_open()) {
    stream_.close();
  }
}


awaitable<std::size_t> file_stream::read(std::span<std::byte> buffer) {
  if (!stream_.is_open()) {
    throw system_error(std::errc::bad_file_descriptor, "file_stream is closed");
  }
  if (buffer.empty()) {
    co_return 0;
  }

  co_return co_await thread_pool_executor::global().submit([this, buffer]() -> std::size_t {
    if (stream_.eof()) {
      return 0;
    }

    stream_.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    const auto count = stream_.gcount();

    if (stream_.bad()) {
      throw system_error(std::errc::io_error, "file read failed");
    }

    return static_cast<std::size_t>(count);
  });
}


awaitable<std::size_t> file_stream::write(std::span<const std::byte> buffer) {
  if (!stream_.is_open()) {
    throw system_error(std::errc::bad_file_descriptor, "file_stream is closed");
  }

  if (buffer.empty()) {
    co_return 0;
  }

  co_return co_await thread_pool_executor::global().submit([this, buffer]() -> std::size_t {
    stream_.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    if (!stream_) {
      throw system_error(std::errc::io_error, "file write failed");
    }
    return buffer.size();
  });
}


std::uint64_t file_stream::seek(std::int64_t offset, std::ios::seekdir dir) {
  if (!stream_.is_open()) {
    throw system_error(std::errc::bad_file_descriptor, "file_stream is closed");
  }

  stream_.clear();
  stream_.seekg(static_cast<std::streamoff>(offset), dir);
  stream_.seekp(static_cast<std::streamoff>(offset), dir);

  if (!stream_) {
    throw system_error(std::errc::invalid_seek, "file seek failed");
  }

  const auto pos = stream_.tellg();
  return static_cast<std::uint64_t>(pos != std::streampos(-1) ? pos : stream_.tellp());
}


std::uint64_t file_stream::tell() {
  if (!stream_.is_open()) {
    throw system_error(std::errc::bad_file_descriptor, "file_stream is closed");
  }

  const auto pos = stream_.tellg();
  if (pos != std::streampos(-1)) {
    return static_cast<std::uint64_t>(pos);
  }

  const auto ppos = stream_.tellp();
  if (ppos != std::streampos(-1)) {
    return static_cast<std::uint64_t>(ppos);
  }

  throw system_error(std::errc::io_error, "file tell failed");
}


std::uint64_t file_stream::size() {
  if (!stream_.is_open()) {
    throw system_error(std::errc::bad_file_descriptor, "file_stream is closed");
  }

  const auto current = tell();
  stream_.clear();
  stream_.seekg(0, std::ios::end);
  const auto end_pos = stream_.tellg();
  seek(static_cast<std::int64_t>(current), std::ios::beg);

  if (end_pos == std::streampos(-1)) {
    throw system_error(std::errc::io_error, "file size failed");
  }

  return static_cast<std::uint64_t>(end_pos);
}


awaitable<void> file_stream::flush() {
  if (!stream_.is_open()) {
    throw system_error(std::errc::bad_file_descriptor, "file_stream is closed");
  }

  co_await thread_pool_executor::global().submit([this]() {
    stream_.flush();
    if (!stream_) {
      throw system_error(std::errc::io_error, "file flush failed");
    }
  });
}


} // namespace conserv::io