module conserv.io;

import std;
import conserv;
import :timeout_stream;


namespace conserv::io {


timeout_read_stream::timeout_read_stream(read_stream& inner, std::chrono::milliseconds timeout) noexcept
  : inner_(&inner)
  , timeout_(timeout) {
}


timeout_read_stream::timeout_read_stream(timeout_read_stream&& rhs) noexcept
  : inner_(std::exchange(rhs.inner_, nullptr))
  , timeout_(rhs.timeout_) {
}


timeout_read_stream& timeout_read_stream::operator=(timeout_read_stream&& rhs) noexcept {
  if (this != &rhs) {
    inner_ = std::exchange(rhs.inner_, nullptr);
    timeout_ = rhs.timeout_;
  }
  return *this;
}


awaitable<std::size_t> timeout_read_stream::read(std::span<std::byte> buffer) {
  if (inner_ == nullptr) {
    throw logic_error("timeout_read_stream is not attached to an inner stream");
  }
  if (timeout_ <= std::chrono::milliseconds::zero()) {
    return inner_->read(buffer);
  }
  return with_timeout(inner_->read(buffer), timeout_);
}


timeout_write_stream::timeout_write_stream(write_stream& inner, std::chrono::milliseconds timeout) noexcept
  : inner_(&inner)
  , timeout_(timeout) {
}


timeout_write_stream::timeout_write_stream(timeout_write_stream&& rhs) noexcept
  : inner_(std::exchange(rhs.inner_, nullptr))
  , timeout_(rhs.timeout_) {
}


timeout_write_stream& timeout_write_stream::operator=(timeout_write_stream&& rhs) noexcept {
  if (this != &rhs) {
    inner_ = std::exchange(rhs.inner_, nullptr);
    timeout_ = rhs.timeout_;
  }
  return *this;
}


awaitable<std::size_t> timeout_write_stream::write(std::span<const std::byte> buffer) {
  if (inner_ == nullptr) {
    throw logic_error("timeout_write_stream is not attached to an inner stream");
  }
  if (timeout_ <= std::chrono::milliseconds::zero()) {
    return inner_->write(buffer);
  }
  return with_timeout(inner_->write(buffer), timeout_);
}


awaitable<void> timeout_write_stream::flush() {
  if (inner_ == nullptr) {
    throw logic_error("timeout_write_stream is not attached to an inner stream");
  }
  if (timeout_ <= std::chrono::milliseconds::zero()) {
    co_await inner_->flush();
  } else {
    co_await with_timeout(inner_->flush(), timeout_);
  }
}


timeout_rw_stream::timeout_rw_stream(rw_stream& inner, std::chrono::milliseconds timeout) noexcept
  : inner_(&inner)
  , read_timeout_(timeout)
  , write_timeout_(timeout) {
}


timeout_rw_stream::timeout_rw_stream(
  rw_stream& inner,
  std::chrono::milliseconds read_timeout,
  std::chrono::milliseconds write_timeout
) noexcept
  : inner_(&inner)
  , read_timeout_(read_timeout)
  , write_timeout_(write_timeout) {
}


timeout_rw_stream::timeout_rw_stream(timeout_rw_stream&& rhs) noexcept
  : inner_(std::exchange(rhs.inner_, nullptr))
  , read_timeout_(rhs.read_timeout_)
  , write_timeout_(rhs.write_timeout_) {
}


timeout_rw_stream& timeout_rw_stream::operator=(timeout_rw_stream&& rhs) noexcept {
  if (this != &rhs) {
    inner_ = std::exchange(rhs.inner_, nullptr);
    read_timeout_ = rhs.read_timeout_;
    write_timeout_ = rhs.write_timeout_;
  }
  return *this;
}


awaitable<std::size_t> timeout_rw_stream::read(std::span<std::byte> buffer) {
  if (inner_ == nullptr) {
    throw logic_error("timeout_rw_stream is not attached to an inner stream");
  }
  if (read_timeout_ <= std::chrono::milliseconds::zero()) {
    return inner_->read(buffer);
  }
  return with_timeout(inner_->read(buffer), read_timeout_);
}


awaitable<std::size_t> timeout_rw_stream::write(std::span<const std::byte> buffer) {
  if (inner_ == nullptr) {
    throw logic_error("timeout_rw_stream is not attached to an inner stream");
  }
  if (write_timeout_ <= std::chrono::milliseconds::zero()) {
    return inner_->write(buffer);
  }
  return with_timeout(inner_->write(buffer), write_timeout_);
}


awaitable<void> timeout_rw_stream::flush() {
  if (inner_ == nullptr) {
    throw logic_error("timeout_rw_stream is not attached to an inner stream");
  }
  if (write_timeout_ <= std::chrono::milliseconds::zero()) {
    co_await inner_->flush();
  } else {
    co_await with_timeout(inner_->flush(), write_timeout_);
  }
}


} // namespace conserv::io
