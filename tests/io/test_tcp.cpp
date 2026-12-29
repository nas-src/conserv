#include <gtest/gtest.h>

import std;
import conserv;
import conserv.io;

using namespace std::chrono_literals;
using conserv::task;
using conserv::event_loop;
using conserv::io::ip_address;
using conserv::io::tcp_listener;
using conserv::io::tcp_stream;

namespace {

std::span<const std::byte> as_bytes(std::string_view sv) noexcept {
  return std::as_bytes(std::span{sv});
}

} // namespace


TEST(tcp_test, default_constructed_and_move_semantics) {
  tcp_stream empty_stream;
  EXPECT_FALSE(empty_stream.is_open());
  empty_stream.close(); // Повторное закрытие безопасно

  tcp_listener empty_listener;
  EXPECT_FALSE(empty_listener.is_open());
  empty_listener.close();

  auto listener1 = tcp_listener::bind(ip_address::loopback(), 0);
  EXPECT_TRUE(listener1.is_open());
  EXPECT_GT(listener1.local_port(), 0);

  tcp_listener listener2 = std::move(listener1);
  EXPECT_FALSE(listener1.is_open());
  EXPECT_TRUE(listener2.is_open());

  listener2.close();
  EXPECT_FALSE(listener2.is_open());
}


TEST(tcp_test, echo_single_client) {
  event_loop loop;
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  const std::string payload = "Hello, conserv::io!";
  std::string received_by_client;

  // Серверная корутина
  auto tsk1 = [&]() -> task {
    auto client = co_await listener.accept();
    EXPECT_TRUE(client.is_open());

    std::vector<std::byte> buf(payload.size());
    co_await client.read_exact(buf);
    co_await client.write_all(buf);

    // Закрываем соединение со стороны сервера, чтобы клиент получил EOF
    client.close();
  };

  // Клиентская корутина
  auto tsk2 = [&]() -> task {
    auto stream = co_await tcp_stream::connect(ip_address::loopback(), port);
    EXPECT_TRUE(stream.is_open());

    co_await stream.write_all(as_bytes(payload));

    std::vector<std::byte> reply(payload.size());
    co_await stream.read_exact(reply);
    received_by_client.assign(
      reinterpret_cast<const char*>(reply.data()),
      reply.size()
    );

    // Проверяем, что следующее чтение вернёт 0 (EOF)
    std::array<std::byte, 16> extra{};
    const std::size_t eof_bytes = co_await stream.read(extra);
    EXPECT_EQ(eof_bytes, 0u);

    event_loop::current().stop();
  };

  loop.spawn(tsk1());
  loop.spawn(tsk2());
  loop.run();

  EXPECT_EQ(received_by_client, payload);
}


TEST(tcp_test, large_payload_transfer_chunked) {
  event_loop loop;
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  // 256 КБ гарантированно превышают размер буфера сокета по умолчанию и провоцируют EAGAIN
  constexpr std::size_t payload_size = 256 * 1024;
  std::vector<std::byte> sent_data(payload_size);
  for (std::size_t i = 0; i < payload_size; ++i) {
    sent_data[i] = static_cast<std::byte>(i & 0xFF);
  }

  std::vector<std::byte> received_data(payload_size);

  auto tsk1 = [&]() -> task {
    auto peer = co_await listener.accept();
    co_await peer.read_exact(received_data);
    event_loop::current().stop();
  };

  auto tsk2 = [&]() -> task {
    auto stream = co_await tcp_stream::connect(ip_address::loopback(), port);
    co_await stream.write_all(sent_data);
  };

  loop.spawn(tsk1());
  loop.spawn(tsk2());
  loop.run();

  EXPECT_EQ(received_data, sent_data);
}


TEST(tcp_test, multiple_concurrent_clients) {
  event_loop loop;
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  constexpr int num_clients = 10;
  std::atomic<int> completed_clients{0};

  // Сервер принимает num_clients подключений и запускает обработчик для каждого
  auto tsk1 = [&]() -> task {
    for (int i = 0; i < num_clients; ++i) {
      auto peer = co_await listener.accept();
      event_loop::current().spawn([](tcp_stream s) -> task {
        std::array<std::byte, 4> buf{};
        co_await s.read_exact(buf);
        co_await s.write_all(buf);
      }(std::move(peer)));
    }
  };
  loop.spawn(tsk1());

  auto client_worker = [](
    std::uint16_t server_port,
    int client_index,
    std::atomic<int>& completed
  ) -> task {
    auto stream = co_await tcp_stream::connect(ip_address::loopback(), server_port);

    const std::uint32_t msg = static_cast<std::uint32_t>(1000 + client_index);
    const auto msg_bytes = std::as_bytes(std::span{&msg, 1});
    co_await stream.write_all(msg_bytes);

    std::uint32_t reply = 0;
    co_await stream.read_exact(std::as_writable_bytes(std::span{&reply, 1}));
    EXPECT_EQ(reply, msg);

    if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 == num_clients) {
      event_loop::current().stop();
    }
  };

  for (int i = 0; i < num_clients; ++i) {
    loop.spawn(client_worker(port, i, completed_clients));
  }

  loop.run();

  EXPECT_EQ(completed_clients.load(), num_clients);
}


TEST(tcp_test, read_exact_throws_on_premature_eof) {
  event_loop loop;
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();

  bool caught_system_error = false;

  auto tsk1 = [&]() -> task {
    auto peer = co_await listener.accept();
    // Отправляем только 3 байта и закрываем соединение
    co_await peer.write_all(as_bytes("abc"));
    peer.close();
  };
  loop.spawn(tsk1());

  auto tsk2 = [&]() -> task {
    auto stream = co_await tcp_stream::connect(ip_address::loopback(), port);

    // Пытаемся прочитать 10 байт, но пир закроется после 3
    std::array<std::byte, 10> buf{};
    try {
      co_await stream.read_exact(buf);
    } catch (const std::system_error&) {
      caught_system_error = true;
    }

    event_loop::current().stop();
  };
  loop.spawn(tsk2());

  loop.run();

  EXPECT_TRUE(caught_system_error);
}


TEST(tcp_test, connect_to_refused_port_throws) {
  // Берём свободный порт через bind(0) и сразу закрываем listener, чтобы порт гарантированно не слушался
  std::uint16_t unused_port = 0;
  {
    auto temp_listener = tcp_listener::bind(ip_address::loopback(), 0);
    unused_port = temp_listener.local_port();
  }

  event_loop loop;
  bool caught_connect_error = false;

  auto tsk = [&]() -> task {
    try {
      auto stream = co_await tcp_stream::connect(ip_address::loopback(), unused_port);
      (void)stream;
    } catch (const std::system_error&) {
      caught_connect_error = true;
    }

    event_loop::current().stop();
  };

  loop.spawn(tsk());
  loop.run();

  EXPECT_TRUE(caught_connect_error);
}


TEST(tcp_test, closed_socket_operations_throw_logic_error) {
  event_loop loop;

  auto test_coro = [&]() -> task {
    tcp_stream closed_stream;
    std::array<std::byte, 8> buf{};

    EXPECT_THROW(co_await closed_stream.read(buf), conserv::logic_error);
    EXPECT_THROW(co_await closed_stream.write(buf), conserv::logic_error);

    tcp_listener closed_listener;
    EXPECT_THROW(closed_listener.local_port(), conserv::logic_error);
    EXPECT_THROW(co_await closed_listener.accept(), conserv::logic_error);

    // Проверка move-assignment
    auto l1 = tcp_listener::bind(ip_address::loopback(), 0);
    auto l2 = tcp_listener::bind(ip_address::loopback(), 0);
    const auto port2 = l2.local_port();

    l1 = std::move(l2);
    EXPECT_FALSE(l2.is_open());
    EXPECT_TRUE(l1.is_open());
    EXPECT_EQ(l1.local_port(), port2);

    event_loop::current().stop();
  };

  loop.spawn(test_coro());
  loop.run();
}


TEST(tcp_test, cancellation_and_timeout_on_accept_and_read) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();
  event_loop loop;

  bool accept_cancelled = false;
  bool read_timed_out = false;
  std::string data_after_timeout;

  auto accept_coro = [&]() -> task {
    try {
      auto peer = co_await listener.accept();
      (void)peer;
    } catch (const conserv::cancelled_error&) {
      accept_cancelled = true;
    }
  };

  auto server_coro = [&]() -> task {
    // 1. Отмена accept() через stop_token
    std::stop_source stop_src;
    event_loop::current().spawn(
      conserv::with_stop_token(accept_coro(), stop_src.get_token())
    );
    co_await conserv::sleep(10ms);
    stop_src.request_stop();
    co_await conserv::sleep(10ms);
    EXPECT_TRUE(accept_cancelled);

    // 2. Принимаем реального клиента, который задерживает отправку
    auto peer = co_await listener.accept();

    std::array<std::byte, 16> buf{};
    try {
      co_await conserv::with_timeout(peer.read(buf), 15ms);
    } catch (const conserv::timeout_error&) {
      read_timed_out = true;
    }

    // После таймаута сокет должен оставаться рабочим и принять отложенные данные
    const std::size_t n = co_await peer.read(buf);
    data_after_timeout.assign(reinterpret_cast<const char*>(buf.data()), n);

    event_loop::current().stop();
  };

  auto client_coro = [&]() -> task {
    co_await conserv::sleep(25ms);
    auto stream = co_await tcp_stream::connect(ip_address::loopback(), port);
    // Ждём дольше таймаута сервера (15ms), затем отправляем данные
    co_await conserv::sleep(30ms);
    co_await stream.write_all(as_bytes("delayed_ok"));
  };

  loop.spawn(server_coro());
  loop.spawn(client_coro());
  loop.run();

  EXPECT_TRUE(accept_cancelled);
  EXPECT_TRUE(read_timed_out);
  EXPECT_EQ(data_after_timeout, "delayed_ok");
}


TEST(tcp_test, concurrent_read_and_write_on_same_stream) {
  auto listener = tcp_listener::bind(ip_address::loopback(), 0);
  const std::uint16_t port = listener.local_port();
  event_loop loop;

  constexpr std::size_t msg_size = 64 * 1024;
  std::vector<std::byte> client_to_server(msg_size, std::byte{0xAA});
  std::vector<std::byte> server_to_client(msg_size, std::byte{0x55});
  std::vector<std::byte> server_received(msg_size);
  std::vector<std::byte> client_received(msg_size);

  std::atomic<int> done_count{0};
  auto mark_done = [&]() noexcept {
    if (done_count.fetch_add(1, std::memory_order_acq_rel) + 1 == 4) {
      event_loop::current().stop();
    }
  };

  auto read_worker = [](
    std::shared_ptr<tcp_stream> stream,
    std::span<std::byte> out,
    auto& done_fn
  ) -> task {
    co_await stream->read_exact(out);
    done_fn();
  };

  auto write_worker = [](
    std::shared_ptr<tcp_stream> stream,
    std::span<const std::byte> data,
    auto& done_fn
  ) -> task {
    co_await stream->write_all(data);
    done_fn();
  };

  auto server_coro = [&]() -> task {
    auto peer = std::make_shared<tcp_stream>(co_await listener.accept());
    event_loop::current().spawn(read_worker(peer, server_received, mark_done));
    event_loop::current().spawn(write_worker(peer, server_to_client, mark_done));
  };

  auto client_coro = [&]() -> task {
    auto stream = std::make_shared<tcp_stream>(
      co_await tcp_stream::connect(ip_address::loopback(), port)
    );
    event_loop::current().spawn(read_worker(stream, client_received, mark_done));
    event_loop::current().spawn(write_worker(stream, client_to_server, mark_done));
  };

  loop.spawn(server_coro());
  loop.spawn(client_coro());

  conserv::loop_runner runner(loop, 4);
  runner.wait();

  EXPECT_EQ(server_received, client_to_server);
  EXPECT_EQ(client_received, server_to_client);
}


