module;

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/event.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

module conserv.io;

import std;
import conserv;
import :tcp_listener;


namespace conserv::io {
namespace {


constexpr std::uintptr_t invalid_handle = static_cast<std::uintptr_t>(-1);
constexpr int            backlog = 128;


void configure_nonblocking_socket(int handle) {
  int flags = ::fcntl(handle, F_GETFL, 0);
  if (flags == -1 || ::fcntl(handle, F_SETFL, flags | O_NONBLOCK) == -1) {
    throw system_error(errno, "fcntl(O_NONBLOCK) failed");
  }

#ifdef SO_NOSIGPIPE
  int one = 1;
  ::setsockopt(handle, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
}


/// @brief Awaiter одноразового ожидания готовности дескриптора через `detail::event_loop_impl`.
class fd_awaiter {
public:
  fd_awaiter(int fd, std::int16_t filter, std::stop_token token) noexcept
    : fd_(fd)
    , filter_(filter)
    , token_(std::move(token)) {
  }

  fd_awaiter(const fd_awaiter&) = delete;
  fd_awaiter& operator=(const fd_awaiter&) = delete;

  ~fd_awaiter() noexcept {
    if (loop_impl_ != nullptr) {
      loop_impl_->release_fd(fd_, filter_, waiter_);
    }
  }

  bool await_ready() const noexcept {
    return token_.stop_requested();
  }

  bool await_suspend(std::coroutine_handle<> caller) noexcept {
    try {
      auto& impl = detail::event_loop_impl::current();
      loop_impl_ = &impl;
      waiter_.coroutine = caller;
      return loop_impl_->arm_fd(fd_, filter_, waiter_, token_);
    } catch (...) {
      arm_error_ = std::current_exception();
      return false;
    }
  }

  void await_resume() {
    if (arm_error_) {
      std::rethrow_exception(arm_error_);
    }

    if (token_.stop_requested()) {
      throw cancelled_error();
    }

    if (waiter_.consume_result() == detail::wait_result::cancelled) {
      throw cancelled_error();
    }
  }

private:
  int                      fd_;
  std::int16_t             filter_;
  std::stop_token          token_;
  detail::event_loop_impl* loop_impl_ = nullptr;
  detail::io_waiter        waiter_{};
  std::exception_ptr       arm_error_{};
};


} // namespace


tcp_listener tcp_listener::bind(const ip_address& host, std::uint16_t port) {
  int handle = ::socket(AF_INET, SOCK_STREAM, 0);
  if (handle == -1) {
    throw system_error(errno, "socket() failed");
  }

  tcp_listener listener(static_cast<std::uintptr_t>(handle));
  configure_nonblocking_socket(handle);

  int one = 1;
  ::setsockopt(handle, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(host.to_uint());

  if (::bind(handle, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == -1) {
    throw system_error(errno, "bind() failed");
  }

  if (::listen(handle, backlog) == -1) {
    throw system_error(errno, "listen() failed");
  }

  return listener;
}


tcp_listener::tcp_listener() noexcept
  : handle_(invalid_handle) {
}


tcp_listener::tcp_listener(std::uintptr_t handle) noexcept
  : handle_(handle) {
}


tcp_listener::tcp_listener(tcp_listener&& rhs) noexcept
  : handle_(std::exchange(rhs.handle_, invalid_handle)) {
}


tcp_listener::~tcp_listener() {
  close();
}


tcp_listener& tcp_listener::operator=(tcp_listener&& rhs) noexcept {
  if (this != &rhs) {
    close();
    handle_ = std::exchange(rhs.handle_, invalid_handle);
  }
  return *this;
}


bool tcp_listener::is_open() const noexcept {
  return handle_ != invalid_handle;
}


std::uintptr_t tcp_listener::native_handle() const noexcept {
  return handle_;
}


void tcp_listener::close() noexcept {
  if (handle_ != invalid_handle) {
    const int fd = static_cast<int>(std::exchange(handle_, invalid_handle));
    ::close(fd);
  }
}


std::uint16_t tcp_listener::local_port() const {
  if (!is_open()) {
    throw logic_error("tcp_listener::local_port() called on closed socket");
  }

  sockaddr_in addr{};
  socklen_t len = sizeof(addr);
  if (::getsockname(static_cast<int>(handle_), reinterpret_cast<sockaddr*>(&addr), &len) == -1) {
    throw system_error(errno, "getsockname() failed");
  }
  return ntohs(addr.sin_port);
}


awaitable<tcp_stream> tcp_listener::accept() {
  if (!is_open()) {
    throw logic_error("tcp_listener::accept() called on closed socket");
  }

  auto token = co_await current_stop_token();
  if (token.stop_requested()) {
    throw cancelled_error();
  }

  const int fd = static_cast<int>(handle_);
  while (true) {
    sockaddr_in client_addr{};
    socklen_t len = sizeof(client_addr);
    int client_handle = ::accept(fd, reinterpret_cast<sockaddr*>(&client_addr), &len);

    if (client_handle >= 0) {
      tcp_stream stream(static_cast<std::uintptr_t>(client_handle));
      configure_nonblocking_socket(client_handle);
      co_return stream;
    }

    if (errno == EINTR || errno == ECONNABORTED || errno == EPROTO) {
      continue;
    }

    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      co_await fd_awaiter{fd, EVFILT_READ, token};
      continue;
    }

    throw system_error(errno, "accept() failed");
  }
}


} // namespace conserv::io
