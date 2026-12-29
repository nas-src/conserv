module conserv.io;

import std;
import conserv;
import :stream;


namespace conserv::io {


awaitable<void> read_stream::read_exact(std::span<std::byte> buffer) {
  std::size_t total_read = 0;
  while (total_read < buffer.size()) {
    std::size_t n = co_await read(buffer.subspan(total_read));
    if (n == 0) {
      throw system_error(std::errc::connection_reset, "read_exact() unexpected EOF");
    }
    total_read += n;
  }
}


awaitable<void> write_stream::flush() {
  co_return;
}


awaitable<void> write_stream::write_all(std::span<const std::byte> buffer) {
  std::size_t total_written = 0;
  while (total_written < buffer.size()) {
    std::size_t n = co_await write(buffer.subspan(total_written));
    if (n == 0) {
      throw system_error(std::errc::broken_pipe, "write_all() broken pipe");
    }
    total_written += n;
  }
}


awaitable<std::uint64_t> copy(read_stream& src, write_stream& dst, std::span<std::byte> buffer) {
  if (buffer.empty()) {
    throw invalid_argument("io::copy() buffer cannot be empty");
  }

  std::uint64_t total = 0;
  while (true) {
    const std::size_t n = co_await src.read(buffer);
    if (n == 0) {
      break;
    }
    co_await dst.write_all(buffer.first(n));
    total += n;
  }

  co_return total;
}


awaitable<std::uint64_t> copy(read_stream& src, write_stream& dst) {
  std::array<std::byte, 16 * 1024> buffer{};
  co_return co_await copy(src, dst, buffer);
}


awaitable<std::uint64_t> copy_n(read_stream& src, write_stream& dst, std::uint64_t max_bytes) {
  std::array<std::byte, 16 * 1024> buffer{};
  std::uint64_t remaining = max_bytes;
  std::uint64_t total = 0;

  while (remaining > 0) {
    const std::size_t to_read = static_cast<std::size_t>(
      std::min<std::uint64_t>(buffer.size(), remaining)
    );
    const std::size_t n = co_await src.read(std::span{buffer}.first(to_read));
    if (n == 0) {
      break;
    }
    co_await dst.write_all(std::span{buffer}.first(n));
    total += n;
    remaining -= n;
  }

  co_return total;
}


} // namespace conserv::io