module conserv.io;

import std;
import conserv;
import :buffered_stream;


namespace conserv::io {


buffered_read_stream::buffered_read_stream(read_stream& inner, std::size_t capacity)
  : inner_(&inner)
  , buffer_(std::max<std::size_t>(1, capacity)) {
}


buffered_read_stream::buffered_read_stream(buffered_read_stream&& rhs) noexcept
  : inner_(std::exchange(rhs.inner_, nullptr))
  , buffer_(std::move(rhs.buffer_))
  , head_(std::exchange(rhs.head_, 0))
  , tail_(std::exchange(rhs.tail_, 0)) {
}


buffered_read_stream& buffered_read_stream::operator=(buffered_read_stream&& rhs) noexcept {
  if (this != &rhs) {
    inner_ = std::exchange(rhs.inner_, nullptr);
    buffer_ = std::move(rhs.buffer_);
    head_ = std::exchange(rhs.head_, 0);
    tail_ = std::exchange(rhs.tail_, 0);
  }
  return *this;
}


void buffered_read_stream::ensure_attached() const {
  if (inner_ == nullptr) {
    throw logic_error("buffered_read_stream is not attached to an inner stream");
  }
}


std::span<const std::byte> buffered_read_stream::buffered() const {
  ensure_attached();
  return std::span<const std::byte>{buffer_.data() + head_, tail_ - head_};
}


std::size_t buffered_read_stream::available() const {
  ensure_attached();
  return tail_ - head_;
}


void buffered_read_stream::consume(std::size_t n) {
  ensure_attached();
  n = std::min(n, available());
  head_ += n;
  if (head_ == tail_) {
    head_ = 0;
    tail_ = 0;
  }
}


void buffered_read_stream::compact() {
  ensure_attached();
  if (head_ == 0) {
    return;
  }

  const std::size_t unread = available();
  if (unread > 0) {
    std::memmove(buffer_.data(), buffer_.data() + head_, unread);
  }
  head_ = 0;
  tail_ = unread;
}


awaitable<std::size_t> buffered_read_stream::fill() {
  ensure_attached();
  if (tail_ == buffer_.size()) {
    compact();
  }

  if (tail_ == buffer_.size()) {
    throw length_error("buffered_read_stream buffer is full");
  }

  const std::size_t n = co_await inner_->read(
    std::span<std::byte>{buffer_.data() + tail_, buffer_.size() - tail_}
  );

  tail_ += n;
  co_return n;
}


awaitable<std::size_t> buffered_read_stream::read(std::span<std::byte> out) {
  ensure_attached();
  if (out.empty()) {
    co_return 0;
  }

  // 1. Если в буфере есть данные — отдаём их сразу без системного вызова
  if (const std::size_t avail = available(); avail > 0) {
    const std::size_t to_copy = std::min(avail, out.size());
    std::memcpy(out.data(), buffer_.data() + head_, to_copy);
    consume(to_copy);
    co_return to_copy;
  }

  // 2. Если запрос больше внутреннего буфера — читаем напрямую в целевой буфер
  if (out.size() >= buffer_.size()) {
    co_return co_await inner_->read(out);
  }

  // 3. Иначе пополняем внутренний буфер и копируем из него
  const std::size_t n = co_await fill();
  if (n == 0) {
    co_return 0;
  }

  const std::size_t to_copy = std::min(n, out.size());
  std::memcpy(out.data(), buffer_.data() + head_, to_copy);
  consume(to_copy);
  co_return to_copy;
}


awaitable<std::span<const std::byte>> buffered_read_stream::read_until(
  std::span<const std::byte> delimiter,
  std::size_t max_bytes
) {
  ensure_attached();
  if (delimiter.empty()) {
    co_return std::span<const std::byte>{};
  }

  std::size_t searched_offset = 0;

  while (true) {
    const auto current = buffered();

    // Ищем разделитель, начиная чуть раньше предыдущей позиции (на случай разрыва на границе чанков)
    const std::size_t start_pos =
      (searched_offset >= delimiter.size()) ?
      (searched_offset - delimiter.size() + 1) : 0;

    if (current.size() >= delimiter.size()) {
      auto search_span = current.subspan(start_pos);
      auto found = std::ranges::search(search_span, delimiter);
      if (!found.empty()) {
        const auto end_offset = static_cast<std::size_t>(found.end() - current.begin());
        if (end_offset > max_bytes) {
          throw length_error("read_until exceeded max_bytes limit");
        }
        co_return current.subspan(0, end_offset);
      }
    }

    if (current.size() >= max_bytes) {
      throw length_error("read_until exceeded max_bytes limit");
    }

    searched_offset = current.size();

    // Если в буфере нет свободного места, освобождаем уже прочитанный хвост,
    // а затем при необходимости расширяем буфер, но не больше max_bytes.
    if (tail_ == buffer_.size()) {
      compact();
      if (tail_ == buffer_.size() && buffer_.size() < max_bytes) {
        const std::size_t doubled =
          (buffer_.size() > max_bytes / 2) ? max_bytes : buffer_.size() * 2;
        const std::size_t next_size =
          std::min(max_bytes, std::max(doubled, buffer_.size() + 1));
        buffer_.resize(next_size);
      }
    }

    if (co_await fill() == 0) {
      co_return std::span<const std::byte>{}; // EOF до нахождения разделителя
    }
  }
}


awaitable<std::string_view> buffered_read_stream::read_until(
  std::string_view delimiter,
  std::size_t max_bytes
) {
  ensure_attached();
  auto bytes = co_await read_until(std::as_bytes(std::span{delimiter}), max_bytes);
  co_return std::string_view{
    reinterpret_cast<const char*>(bytes.data()),
    bytes.size()
  };
}


buffered_write_stream::buffered_write_stream(write_stream& inner, std::size_t capacity)
  : inner_(&inner)
  , buffer_(std::max<std::size_t>(1, capacity)) {
}


buffered_write_stream::buffered_write_stream(buffered_write_stream&& rhs) noexcept
  : inner_(std::exchange(rhs.inner_, nullptr))
  , buffer_(std::move(rhs.buffer_))
  , size_(std::exchange(rhs.size_, 0)) {
}


buffered_write_stream& buffered_write_stream::operator=(buffered_write_stream&& rhs) noexcept {
  if (this != &rhs) {
    inner_ = std::exchange(rhs.inner_, nullptr);
    buffer_ = std::move(rhs.buffer_);
    size_ = std::exchange(rhs.size_, 0);
  }
  return *this;
}


void buffered_write_stream::ensure_attached() const {
  if (inner_ == nullptr) {
    throw logic_error("buffered_write_stream is not attached to an inner stream");
  }
}


std::size_t buffered_write_stream::pending() const {
  ensure_attached();
  return size_;
}


awaitable<void> buffered_write_stream::flush() {
  ensure_attached();
  if (size_ > 0) {
    const std::size_t to_write = size_;
    size_ = 0;
    co_await inner_->write_all(std::span<const std::byte>{buffer_.data(), to_write});
  }
}


awaitable<std::size_t> buffered_write_stream::write(std::span<const std::byte> data) {
  ensure_attached();
  if (data.empty()) {
    co_return 0;
  }

  const std::size_t total = data.size();

  // Если данные целиком помещаются в свободное место буфера — просто копируем
  if (data.size() <= buffer_.size() - size_) {
    std::memcpy(buffer_.data() + size_, data.data(), data.size());
    size_ += data.size();
    co_return total;
  }

  // Если в буфере уже что-то накопилось — дозаполняем его до конца и сбрасываем
  if (size_ > 0) {
    const std::size_t space = buffer_.size() - size_;
    std::memcpy(buffer_.data() + size_, data.data(), space);
    size_ = buffer_.size();
    data = data.subspan(space);
    co_await flush();
  }

  // Крупный остаток (>= размера буфера) пишем напрямую в inner_ без промежуточного копирования
  if (data.size() >= buffer_.size()) {
    co_await inner_->write_all(data);
    co_return total;
  }

  // Оставшийся небольшой хвост кладём в пустой буфер
  std::memcpy(buffer_.data(), data.data(), data.size());
  size_ = data.size();
  co_return total;
}


} // namespace conserv::io
