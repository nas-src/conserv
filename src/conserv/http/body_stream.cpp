module conserv.http;

import std;
import conserv;
import conserv.io;
import :body_stream;


namespace conserv::http {


fixed_read_stream::fixed_read_stream(io::buffered_read_stream& reader, std::uint64_t length) noexcept
  : reader_(&reader)
  , remaining_(length) {
}


fixed_read_stream::fixed_read_stream(fixed_read_stream&& rhs) noexcept
  : reader_(std::exchange(rhs.reader_, nullptr))
  , remaining_(std::exchange(rhs.remaining_, 0)) {
}


fixed_read_stream& fixed_read_stream::operator=(fixed_read_stream&& rhs) noexcept {
  if (this != &rhs) {
    reader_ = std::exchange(rhs.reader_, nullptr);
    remaining_ = std::exchange(rhs.remaining_, 0);
  }
  return *this;
}


bool fixed_read_stream::eof() const noexcept {
  return remaining_ == 0;
}


awaitable<std::size_t> fixed_read_stream::read(std::span<std::byte> buffer) {
  if (reader_ == nullptr) {
    throw logic_error("fixed_read_stream is moved-from");
  }
  if (buffer.empty() || remaining_ == 0) {
    co_return 0;
  }

  const auto to_read = static_cast<std::size_t>(
    std::min<std::uint64_t>(remaining_, buffer.size())
  );

  const std::size_t n = co_await reader_->read(buffer.subspan(0, to_read));
  if (n == 0) {
    throw system_error(std::errc::connection_reset, "unexpected EOF while reading fixed-length HTTP body");
  }

  remaining_ -= n;
  co_return n;
}


bounded_read_stream::bounded_read_stream(io::read_stream& inner, std::size_t max_bytes) noexcept
  : inner_(&inner)
  , max_bytes_(max_bytes) {
}


bounded_read_stream::bounded_read_stream(bounded_read_stream&& rhs) noexcept
  : inner_(std::exchange(rhs.inner_, nullptr))
  , max_bytes_(std::exchange(rhs.max_bytes_, 0))
  , total_read_(std::exchange(rhs.total_read_, 0)) {
}


bounded_read_stream& bounded_read_stream::operator=(bounded_read_stream&& rhs) noexcept {
  if (this != &rhs) {
    inner_ = std::exchange(rhs.inner_, nullptr);
    max_bytes_ = std::exchange(rhs.max_bytes_, 0);
    total_read_ = std::exchange(rhs.total_read_, 0);
  }
  return *this;
}


std::size_t bounded_read_stream::bytes_read() const noexcept {
  return total_read_;
}


awaitable<std::size_t> bounded_read_stream::read(std::span<std::byte> buffer) {
  if (inner_ == nullptr) {
    throw logic_error("bounded_read_stream is moved-from");
  }
  const std::size_t n = co_await inner_->read(buffer);
  total_read_ += n;
  if (total_read_ > max_bytes_) {
    throw length_error(
      std::format("HTTP body exceeds maximum allowed size of {} bytes", max_bytes_)
    );
  }
  co_return n;
}


chunked_read_stream::chunked_read_stream(io::buffered_read_stream& reader, std::size_t max_line_size) noexcept
  : reader_(&reader)
  , max_line_size_(max_line_size) {
}


chunked_read_stream::chunked_read_stream(chunked_read_stream&& rhs) noexcept
  : reader_(std::exchange(rhs.reader_, nullptr))
  , max_line_size_(std::exchange(rhs.max_line_size_, 0))
  , remaining_(std::exchange(rhs.remaining_, 0))
  , state_(std::exchange(rhs.state_, state::done)) {
}


chunked_read_stream& chunked_read_stream::operator=(chunked_read_stream&& rhs) noexcept {
  if (this != &rhs) {
    reader_ = std::exchange(rhs.reader_, nullptr);
    max_line_size_ = std::exchange(rhs.max_line_size_, 0);
    remaining_ = std::exchange(rhs.remaining_, 0);
    state_ = std::exchange(rhs.state_, state::done);
  }
  return *this;
}


awaitable<std::size_t> chunked_read_stream::read(std::span<std::byte> buffer) {
  if (reader_ == nullptr) {
    throw logic_error("chunked_read_stream is moved-from");
  }
  if (buffer.empty() || state_ == state::done) {
    co_return 0;
  }

  while (state_ != state::done) {
    switch (state_) {
      case state::read_size: {
        std::string_view line = co_await reader_->read_until("\r\n", max_line_size_);
        if (line.empty()) {
          throw system_error(std::errc::protocol_error, "unexpected EOF reading chunk size");
        }

        const auto parsed_size = parse_chunk_size_line(line);
        reader_->consume(line.size());

        if (!parsed_size) {
          throw system_error(std::errc::protocol_error, "invalid HTTP chunk size");
        }

        remaining_ = *parsed_size;
        state_ = (remaining_ == 0) ? state::read_trailers : state::read_data;
        break;
      }

      case state::read_data: {
        const auto to_read = static_cast<std::size_t>(
          std::min<std::uint64_t>(remaining_, buffer.size())
        );

        const std::size_t n = co_await reader_->read(buffer.subspan(0, to_read));
        if (n == 0) {
          throw system_error(std::errc::protocol_error, "unexpected EOF inside HTTP chunk payload");
        }

        remaining_ -= n;
        if (remaining_ == 0) {
          state_ = state::read_data_crlf;
        }
        co_return n;
      }

      case state::read_data_crlf: {
        std::array<std::byte, 2> crlf;
        co_await reader_->read_exact(crlf);
        if (crlf[0] != std::byte{'\r'} || crlf[1] != std::byte{'\n'}) {
          throw system_error(std::errc::protocol_error, "missing CRLF after HTTP chunk payload");
        }
        state_ = state::read_size;
        break;
      }

      case state::read_trailers: {
        while (true) {
          std::string_view line = co_await reader_->read_until("\r\n", max_line_size_);
          if (line.empty()) {
            throw system_error(std::errc::protocol_error, "unexpected EOF reading HTTP chunk trailers");
          }

          const bool is_empty_line = (line == "\r\n");
          reader_->consume(line.size());

          if (is_empty_line) {
            state_ = state::done;
            co_return 0;
          }
        }
      }

      case state::done:
        co_return 0;
    }
  }

  co_return 0;
}


bool chunked_read_stream::eof() const noexcept {
  return state_ == state::done;
}


std::optional<std::uint64_t> chunked_read_stream::parse_chunk_size_line(std::string_view line) noexcept {
  if (line.size() < 2 || !line.ends_with("\r\n")) {
    return std::nullopt;
  }
  line.remove_suffix(2);

  // Отбрасываем chunk-extensions (например, "1a;ext=val" -> "1a")
  if (const auto semi = line.find(';'); semi != std::string_view::npos) {
    line = line.substr(0, semi);
  }

  // Убираем опциональные пробелы/табы (BWS) перед ';' или CRLF
  while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
    line.remove_suffix(1);
  }

  if (line.empty()) {
    return std::nullopt;
  }

  std::uint64_t size = 0;
  const auto* end = line.data() + line.size();
  auto [ptr, ec] = std::from_chars(line.data(), end, size, 16);

  if (ec != std::errc{} || ptr != end) {
    return std::nullopt;
  }

  return size;
}


fixed_write_stream::fixed_write_stream(io::buffered_write_stream& writer, std::uint64_t length) noexcept
  : writer_(&writer)
  , remaining_(length) {
}


fixed_write_stream::fixed_write_stream(fixed_write_stream&& rhs) noexcept
  : writer_(std::exchange(rhs.writer_, nullptr))
  , remaining_(std::exchange(rhs.remaining_, 0)) {
}


fixed_write_stream& fixed_write_stream::operator=(fixed_write_stream&& rhs) noexcept {
  if (this != &rhs) {
    writer_ = std::exchange(rhs.writer_, nullptr);
    remaining_ = std::exchange(rhs.remaining_, 0);
  }
  return *this;
}


bool fixed_write_stream::is_complete() const noexcept {
  return remaining_ == 0;
}


awaitable<std::size_t> fixed_write_stream::write(std::span<const std::byte> buffer) {
  if (writer_ == nullptr) {
    throw logic_error("fixed_write_stream is moved-from");
  }
  if (buffer.empty()) {
    co_return 0;
  }

  if (buffer.size() > remaining_) {
    throw system_error(std::errc::protocol_error, "attempt to write more bytes than declared in Content-Length");
  }

  const std::size_t n = co_await writer_->write(buffer);
  remaining_ -= n;
  co_return n;
}


awaitable<void> fixed_write_stream::flush() {
  if (writer_ == nullptr) {
    throw logic_error("fixed_write_stream is moved-from");
  }
  co_await writer_->flush();
}


chunked_write_stream::chunked_write_stream(io::buffered_write_stream& writer) noexcept
  : writer_(&writer) {
}


chunked_write_stream::chunked_write_stream(chunked_write_stream&& rhs) noexcept
  : writer_(std::exchange(rhs.writer_, nullptr))
  , finished_(std::exchange(rhs.finished_, true)) {
}


chunked_write_stream& chunked_write_stream::operator=(chunked_write_stream&& rhs) noexcept {
  if (this != &rhs) {
    writer_ = std::exchange(rhs.writer_, nullptr);
    finished_ = std::exchange(rhs.finished_, true);
  }
  return *this;
}


awaitable<std::size_t> chunked_write_stream::write(std::span<const std::byte> buffer) {
  if (writer_ == nullptr) {
    throw logic_error("chunked_write_stream is moved-from");
  }
  if (finished_) {
    throw system_error(std::errc::protocol_error, "cannot write to a finished chunked_write_stream");
  }

  if (buffer.empty()) {
    co_return 0;
  }

  // Форматируем заголовок чанка "<hex>\r\n" на стеке без аллокаций в куче
  std::array<char, 20> header_buf;
  auto [ptr, ec] = std::to_chars(header_buf.data(), header_buf.data() + header_buf.size() - 2, buffer.size(), 16);
  *ptr++ = '\r';
  *ptr++ = '\n';

  const auto header_span = std::as_bytes(
    std::span<const char>{header_buf.data(), static_cast<std::size_t>(ptr - header_buf.data())}
  );

  constexpr std::array<std::byte, 2> crlf{std::byte{'\r'}, std::byte{'\n'}};

  co_await writer_->write_all(header_span);
  co_await writer_->write_all(buffer);
  co_await writer_->write_all(crlf);

  co_return buffer.size();
}


awaitable<void> chunked_write_stream::flush() {
  if (writer_ == nullptr) {
    throw logic_error("chunked_write_stream is moved-from");
  }
  co_await writer_->flush();
}


awaitable<void> chunked_write_stream::finish() {
  if (writer_ == nullptr) {
    throw logic_error("chunked_write_stream is moved-from");
  }
  if (finished_) {
    co_return;
  }

  finished_ = true;
  constexpr std::string_view final_chunk = "0\r\n\r\n";
  co_await writer_->write_all(std::as_bytes(std::span{final_chunk}));
  co_await writer_->flush();
}


} // namespace conserv::http