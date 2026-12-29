module conserv.crypto;

import std;


namespace conserv::crypto::sha256 {
namespace {


// H0..H7 — первые 32 бита дробных частей квадратных корней первых 8 простых чисел
constexpr std::array<std::uint32_t, 8> initial_state{
  0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
  0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u,
};

// K0..K63 — первые 32 бита дробных частей кубических корней первых 64 простых чисел
constexpr std::array<std::uint32_t, 64> round_constants{
  0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
  0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
  0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
  0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
  0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
  0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
  0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
  0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};


constexpr std::uint32_t rotr(std::uint32_t x, unsigned n) noexcept {
  return (x >> n) | (x << (32u - n));
}


} // namespace


hasher::hasher() noexcept {
  reset();
}


void hasher::reset() noexcept {
  state_ = initial_state;
  buffer_len_ = 0;
  total_bytes_ = 0;
}


void hasher::process_block(const std::uint8_t* block) noexcept {
  std::array<std::uint32_t, 64> w{};

  for (std::size_t i = 0; i < 16; ++i) {
    w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
           (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
           (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
            static_cast<std::uint32_t>(block[i * 4 + 3]);
  }

  for (std::size_t i = 16; i < 64; ++i) {
    const auto s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const auto s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }

  auto a = state_[0], b = state_[1], c = state_[2], d = state_[3];
  auto e = state_[4], f = state_[5], g = state_[6], h = state_[7];

  for (std::size_t i = 0; i < 64; ++i) {
    const auto S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    const auto ch = (e & f) ^ (~e & g);
    const auto temp1 = h + S1 + ch + round_constants[i] + w[i];
    const auto S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    const auto maj = (a & b) ^ (a & c) ^ (b & c);
    const auto temp2 = S0 + maj;

    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }

  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
  state_[5] += f;
  state_[6] += g;
  state_[7] += h;
}


void hasher::update(std::span<const std::byte> data) noexcept {
  if (data.empty()) {
    return;
  }

  const auto* ptr = reinterpret_cast<const std::uint8_t*>(data.data());
  std::size_t remaining = data.size();
  total_bytes_ += remaining;

  // Дополняем частично заполненный буфер
  if (buffer_len_ > 0) {
    const auto take = std::min(block_size - buffer_len_, remaining);
    std::memcpy(buffer_.data() + buffer_len_, ptr, take);
    buffer_len_ += take;
    ptr += take;
    remaining -= take;

    if (buffer_len_ == block_size) {
      process_block(buffer_.data());
      buffer_len_ = 0;
    }
  }

  // Обрабатываем целые блоки «на лету»
  while (remaining >= block_size) {
    process_block(ptr);
    ptr += block_size;
    remaining -= block_size;
  }

  // Остаток кладём в буфер
  if (remaining > 0) {
    std::memcpy(buffer_.data(), ptr, remaining);
    buffer_len_ = remaining;
  }
}


digest hasher::finalize() const noexcept {
  // Работаем с копией — исходный hasher остаётся пригодным для повторного использования
  hasher copy = *this;
  const auto bit_len = copy.total_bytes_ * 8;

  // 1. Добавляем бит '1' (0x80)
  copy.buffer_[copy.buffer_len_++] = 0x80;

  // 2. Если длина не помещается в оставшиеся 56 байт — закрываем блок и начинаем новый
  if (copy.buffer_len_ > 56) {
    while (copy.buffer_len_ < block_size) {
      copy.buffer_[copy.buffer_len_++] = 0;
    }
    copy.process_block(copy.buffer_.data());
    copy.buffer_len_ = 0;
  }

  // 3. Добиваем нулями до 56 байт
  while (copy.buffer_len_ < 56) {
    copy.buffer_[copy.buffer_len_++] = 0;
  }

  // 4. Восемь байт длины сообщения в битах, big-endian
  for (int i = 0; i < 8; ++i) {
    copy.buffer_[56 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(bit_len >> (56 - i * 8));
  }

  copy.process_block(copy.buffer_.data());

  // 5. Сериализация состояния в big-endian
  digest result;
  for (std::size_t i = 0; i < 8; ++i) {
    result[i * 4 + 0] = static_cast<std::uint8_t>(copy.state_[i] >> 24);
    result[i * 4 + 1] = static_cast<std::uint8_t>(copy.state_[i] >> 16);
    result[i * 4 + 2] = static_cast<std::uint8_t>(copy.state_[i] >> 8);
    result[i * 4 + 3] = static_cast<std::uint8_t>(copy.state_[i]);
  }
  return result;
}


digest compute(std::span<const std::byte> data) noexcept {
  hasher h;
  h.update(data);
  return h.finalize();
}


} // namespace conserv::crypto::sha256
