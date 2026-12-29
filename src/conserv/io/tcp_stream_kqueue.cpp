module;

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/event.h>
#include <netinet/in.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

module conserv.io;

import std;
import conserv;
import :tcp_stream;


namespace conserv::io {
namespace {


constexpr std::uintptr_t invalid_handle = static_cast<std::uintptr_t>(-1);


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
      loop_impl_ = &detail::event_loop_impl::current();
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


awaitable<tcp_stream> tcp_stream::connect(ip_address host, std::uint16_t port) {
  auto token = co_await current_stop_token();
  if (token.stop_requested()) {
    throw cancelled_error();
  }

  int handle = ::socket(AF_INET, SOCK_STREAM, 0);
  if (handle == -1) {
    throw system_error(errno, "socket() failed");
  }

  tcp_stream stream(static_cast<std::uintptr_t>(handle));

  int flags = ::fcntl(handle, F_GETFL, 0);
  if (flags == -1 || ::fcntl(handle, F_SETFL, flags | O_NONBLOCK) == -1) {
    throw system_error(errno, "fcntl(O_NONBLOCK) failed");
  }

#ifdef SO_NOSIGPIPE
  int one = 1;
  ::setsockopt(handle, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(host.to_uint());

  int res = ::connect(handle, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
  if (res == 0) {
    co_return stream;
  }

  if (errno != EINPROGRESS) {
    throw system_error(errno, "connect() failed");
  }

  // Ждём готовности сокета к записи (означает завершение TCP handshake)
  co_await fd_awaiter{handle, EVFILT_WRITE, token};

  int so_error = 0;
  socklen_t len = sizeof(so_error);

  if (::getsockopt(handle, SOL_SOCKET, SO_ERROR, &so_error, &len) == -1) {
    throw system_error(errno, "getsockopt(SO_ERROR) failed");
  }

  if (so_error != 0) {
    throw system_error(so_error, "async connect failed");
  }

  co_return stream;
}


awaitable<tcp_stream> tcp_stream::connect(std::string_view host, std::uint16_t port) {
  if (host.empty()) {
    throw invalid_argument("tcp_stream::connect() host cannot be empty");
  }

  auto token = co_await current_stop_token();
  if (token.stop_requested()) {
    throw cancelled_error();
  }

  // Быстрый путь для строкового IPv4-адреса без выгрузки в thread_pool_executor
  if (auto ip = ip_address::parse(host)) {
    co_return co_await connect(*ip, port);
  }

  // Асинхронный DNS-резолвинг через глобальный пул потоков
  auto addresses = co_await thread_pool_executor::global().submit([](std::string target_host) {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* res = nullptr;
    const int rc = ::getaddrinfo(target_host.c_str(), nullptr, &hints, &res);
    if (rc != 0 || res == nullptr) {
      throw system_error(EHOSTUNREACH, "DNS resolution failed");
    }

    scope_exit free_res([res] noexcept {
      ::freeaddrinfo(res);
    });

    std::vector<ip_address> ips;
    for (addrinfo* rp = res; rp != nullptr; rp = rp->ai_next) {
      if (rp->ai_family == AF_INET && rp->ai_addr != nullptr) {
        auto* sa = reinterpret_cast<const sockaddr_in*>(rp->ai_addr);
        ips.emplace_back(ntohl(sa->sin_addr.s_addr));
      }
    }

    if (ips.empty()) {
      throw system_error(EHOSTUNREACH, "DNS returned no IPv4 addresses");
    }

    return ips;
  }, std::string(host));

  // Перебираем все IP-адреса до первого успешного подключения
  std::exception_ptr last_error;

  for (const auto& ip : addresses) {
    try {
      co_return co_await connect(ip, port);
    } catch (const cancelled_error&) {
      throw;
    } catch (...) {
      last_error = std::current_exception();
    }
  }

  std::rethrow_exception(last_error);
}


tcp_stream::tcp_stream() noexcept
  : handle_(invalid_handle) {
}


tcp_stream::tcp_stream(std::uintptr_t handle) noexcept
  : handle_(handle) {
}


tcp_stream::tcp_stream(tcp_stream&& rhs) noexcept
  : handle_(std::exchange(rhs.handle_, invalid_handle)) {
}


tcp_stream::~tcp_stream() {
  close();
}


tcp_stream& tcp_stream::operator=(tcp_stream&& rhs) noexcept {
  if (this != &rhs) {
    close();
    handle_ = std::exchange(rhs.handle_, invalid_handle);
  }
  return *this;
}


std::uintptr_t tcp_stream::native_handle() const noexcept {
  return handle_;
}


bool tcp_stream::is_open() const noexcept {
  return handle_ != invalid_handle;
}


bool tcp_stream::is_alive() const noexcept {
  if (!is_open()) {
    return false;
  }

  char probe = 0;
  const ssize_t rc = ::recv(
    static_cast<int>(handle_),
    &probe,
    1,
    MSG_PEEK | MSG_DONTWAIT
  );

  if (rc == 0) {
    return false;
  }

  if (rc > 0) {
    return true;
  }

  return errno == EAGAIN || errno == EWOULDBLOCK;
}


void tcp_stream::close() noexcept {
  if (handle_ != invalid_handle) {
    const int fd = static_cast<int>(std::exchange(handle_, invalid_handle));
    ::close(fd);
  }
}


awaitable<std::size_t> tcp_stream::read(std::span<std::byte> buffer) {
  if (!is_open()) {
    throw logic_error("tcp_stream::read() called on closed socket");
  }

  auto token = co_await current_stop_token();
  if (token.stop_requested()) {
    throw cancelled_error();
  }

  if (buffer.empty()) {
    co_return 0;
  }

  const int fd = static_cast<int>(handle_);
  while (true) {
    const ssize_t n = ::read(fd, buffer.data(), buffer.size());
    if (n >= 0) {
      co_return static_cast<std::size_t>(n);
    }

    if (errno == EINTR) {
      continue;
    }

    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      co_await fd_awaiter{fd, EVFILT_READ, token};
      continue;
    }

    throw system_error(errno, "socket read() failed");
  }
}


awaitable<std::size_t> tcp_stream::write(std::span<const std::byte> buffer) {
  if (!is_open()) {
    throw logic_error("tcp_stream::write() called on closed socket");
  }

  auto token = co_await current_stop_token();
  if (token.stop_requested()) {
    throw cancelled_error();
  }

  if (buffer.empty()) {
    co_return 0;
  }

  const int fd = static_cast<int>(handle_);
  while (true) {
    const ssize_t n = ::write(fd, buffer.data(), buffer.size());
    if (n >= 0) {
      co_return static_cast<std::size_t>(n);
    }

    if (errno == EINTR) {
      continue;
    }

    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      co_await fd_awaiter{fd, EVFILT_WRITE, token};
      continue;
    }

    throw system_error(errno, "socket write() failed");
  }
}


} // namespace conserv::io
