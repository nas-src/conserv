module conserv.crypto;

import std;
import :sha512;


namespace conserv::crypto::sha512 {
namespace {

constexpr std::array<std::uint64_t, 8> initial_state = {
  0x6a09e667f3bcc908ull,
  0xbb67ae8584caa73bull,
  0x3c6ef372fe94f82bull,
  0xa54ff53a5f1d36f1ull,
  0x510e527fade682d1ull,
  0x9b05688c2b3e6c1full,
  0x1f83d9abfb41bd6bull,
  0x5be0cd19137e2179ull
};

constexpr std::array<std::uint64_t, 80> round_constants = {
  0x428a2f98d728ae22ull, 0x7137449123ef65cdull, 0xb5c0fbcfec4d3b2full, 0xe9b5dba58189dbbcull,
  0x3956c25bf348b538ull, 0x59f111f1b605d019ull, 0x923f82a4af194f9bull, 0xab1c5ed5da6d8118ull,
  0xd807aa98a3030242ull, 0x12835b0145706fbeull, 0x243185be4ee4b28cull, 0x550c7dc3d5ffb4e2ull,
  0x72be5d74f27b896full, 0x80deb1fe3b1696b1ull, 0x9bdc06a725c71235ull, 0xc19bf174cf692694ull,
  0xe49b69c19ef14ad2ull, 0xefbe4786384f25e3ull, 0x0fc19dc68b8cd5b5ull, 0x240ca1cc77ac9c65ull,
  0x2de92c6f592b0275ull, 0x4a7484aa6ea6e483ull, 0x5cb0a9dcbd41fbd4ull, 0x76f988da831153b5ull,
  0x983e5152ee66dfabull, 0xa831c66d2db43210ull, 0xb00327c898fb213full, 0xbf597fc7beef0ee4ull,
  0xc6e00bf33da88fc2ull, 0xd5a79147930aa725ull, 0x06ca6351e003826full, 0x142929670a0e6e70ull,
  0x27b70a8546d22ffcull, 0x2e1b21385c26c926ull, 0x4d2c6dfc5ac42aedull, 0x53380d139d95b3dfull,
  0x650a73548baf63deull, 0x766a0abb3c77b2a8ull, 0x81c2c92e47edaee6ull, 0x92722c851482353bull,
  0xa2bfe8a14cf10364ull, 0xa81a664bbc423001ull, 0xc24b8b70d0f89791ull, 0xc76c51a30654be30ull,
  0xd192e819d6ef5218ull, 0xd69906245565a910ull, 0xf40e35855771202aull, 0x106aa07032bbd1b8ull,
  0x19a4c116b8d2d0c8ull, 0x1e376c085141ab53ull, 0x2748774cdf8eeb99ull, 0x34b0bcb5e19b48a8ull,
  0x391c0cb3c5c95a63ull, 0x4ed8aa4ae3418acbull, 0x5b9cca4f7763e373ull, 0x682e6ff3d6b2b8a3ull,
  0x748f82ee5defb2fcull, 0x78a5636f43172f60ull, 0x84c87814a1f0ab72ull, 0x8cc702081a6439ecull,
  0x90befffa23631e28ull, 0xa4506cebde82bde9ull, 0xbef9a3f7b2c67915ull, 0xc67178f2e372532bull,
  0xca273eceea26619cull, 0xd186b8c721c0c207ull, 0xeada7dd6cde0eb1eull, 0xf57d4f7fee6ed178ull,
  0x06f067aa72176fbaull, 0x0a637dc5a2c898a6ull, 0x113f9804bef90daeull, 0x1b710b35131c471bull,
  0x28db77f523047d84ull, 0x32caab7b40c72493ull, 0x3c9ebe0a15c9bebcull, 0x431d67c49c100d4cull,
  0x4cc5d4becb3e42b6ull, 0x597f299cfc657e2aull, 0x5fcb6fab3ad6faecull, 0x6c44198c4a475817ull
};

constexpr std::uint64_t rotr(std::uint64_t x, unsigned int n) noexcept {
  return (x >> n) | (x << (64u - n));
}

constexpr std::uint64_t ch(std::uint64_t x, std::uint64_t y, std::uint64_t z) noexcept {
  return (x & y) ^ (~x & z);
}

constexpr std::uint64_t maj(std::uint64_t x, std::uint64_t y, std::uint64_t z) noexcept {
  return (x & y) ^ (x & z) ^ (y & z);
}

constexpr std::uint64_t big_sigma0(std::uint64_t x) noexcept {
  return rotr(x, 28) ^ rotr(x, 34) ^ rotr(x, 39);
}

constexpr std::uint64_t big_sigma1(std::uint64_t x) noexcept {
  return rotr(x, 14) ^ rotr(x, 18) ^ rotr(x, 41);
}

constexpr std::uint64_t small_sigma0(std::uint64_t x) noexcept {
  return rotr(x, 1) ^ rotr(x, 8) ^ (x >> 7);
}

constexpr std::uint64_t small_sigma1(std::uint64_t x) noexcept {
  return rotr(x, 19) ^ rotr(x, 61) ^ (x >> 6);
}

constexpr std::uint64_t load_be64(const std::uint8_t* p) noexcept {
  return (static_cast<std::uint64_t>(p[0]) << 56) |
         (static_cast<std::uint64_t>(p[1]) << 48) |
         (static_cast<std::uint64_t>(p[2]) << 40) |
         (static_cast<std::uint64_t>(p[3]) << 32) |
         (static_cast<std::uint64_t>(p[4]) << 24) |
         (static_cast<std::uint64_t>(p[5]) << 16) |
         (static_cast<std::uint64_t>(p[6]) << 8)  |
         static_cast<std::uint64_t>(p[7]);
}

constexpr void store_be64(std::uint8_t* p, std::uint64_t v) noexcept {
  p[0] = static_cast<std::uint8_t>((v >> 56) & 0xFFu);
  p[1] = static_cast<std::uint8_t>((v >> 48) & 0xFFu);
  p[2] = static_cast<std::uint8_t>((v >> 40) & 0xFFu);
  p[3] = static_cast<std::uint8_t>((v >> 32) & 0xFFu);
  p[4] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
  p[5] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
  p[6] = static_cast<std::uint8_t>((v >> 8)  & 0xFFu);
  p[7] = static_cast<std::uint8_t>(v & 0xFFu);
}

} // namespace


hasher::hasher() noexcept {
  reset();
}


void hasher::reset() noexcept {
  state_ = initial_state;
  buffer_.fill(0);
  buffer_len_ = 0;
  total_bytes_lo_ = 0;
  total_bytes_hi_ = 0;
}


void hasher::update(std::span<const std::byte> data) noexcept {
  if (data.empty()) {
    return;
  }

  const auto* ptr = reinterpret_cast<const std::uint8_t*>(data.data());
  std::size_t remaining = data.size();

  const std::uint64_t prev_lo = total_bytes_lo_;
  total_bytes_lo_ += static_cast<std::uint64_t>(remaining);
  if (total_bytes_lo_ < prev_lo) {
    ++total_bytes_hi_;
  }

  if (buffer_len_ > 0) {
    const std::size_t space = block_size - buffer_len_;
    if (remaining < space) {
      std::memcpy(buffer_.data() + buffer_len_, ptr, remaining);
      buffer_len_ += remaining;
      return;
    }

    std::memcpy(buffer_.data() + buffer_len_, ptr, space);
    process_block(buffer_.data());
    ptr += space;
    remaining -= space;
    buffer_len_ = 0;
  }

  while (remaining >= block_size) {
    process_block(ptr);
    ptr += block_size;
    remaining -= block_size;
  }

  if (remaining > 0) {
    std::memcpy(buffer_.data(), ptr, remaining);
    buffer_len_ = remaining;
  }
}


digest hasher::finalize() const noexcept {
  hasher copy = *this;

  // Переводим общую длину из байтов в 128-битное количество битов (big-endian)
  const std::uint64_t total_bits_lo = copy.total_bytes_lo_ << 3;
  const std::uint64_t total_bits_hi = (copy.total_bytes_hi_ << 3) | (copy.total_bytes_lo_ >> 61);

  const std::byte pad_one{0x80};
  copy.update(std::span{&pad_one, 1});

  constexpr std::array<std::byte, block_size> zero_block{};
  if (copy.buffer_len_ > 112) {
    copy.update(std::span{zero_block.data(), block_size - copy.buffer_len_});
  }
  if (copy.buffer_len_ < 112) {
    copy.update(std::span{zero_block.data(), 112 - copy.buffer_len_});
  }

  std::array<std::uint8_t, 16> length_bytes{};
  store_be64(length_bytes.data(), total_bits_hi);
  store_be64(length_bytes.data() + 8, total_bits_lo);
  copy.process_block([&]() {
    std::memcpy(copy.buffer_.data() + 112, length_bytes.data(), 16);
    return copy.buffer_.data();
  }());

  digest out{};
  for (std::size_t i = 0; i < 8; ++i) {
    store_be64(out.data() + i * 8, copy.state_[i]);
  }
  return out;
}


void hasher::process_block(const std::uint8_t* block) noexcept {
  std::array<std::uint64_t, 80> w{};

  for (std::size_t i = 0; i < 16; ++i) {
    w[i] = load_be64(block + i * 8);
  }
  for (std::size_t i = 16; i < 80; ++i) {
    w[i] = small_sigma1(w[i - 2]) + w[i - 7] + small_sigma0(w[i - 15]) + w[i - 16];
  }

  std::uint64_t a = state_[0];
  std::uint64_t b = state_[1];
  std::uint64_t c = state_[2];
  std::uint64_t d = state_[3];
  std::uint64_t e = state_[4];
  std::uint64_t f = state_[5];
  std::uint64_t g = state_[6];
  std::uint64_t h = state_[7];

  for (std::size_t i = 0; i < 80; ++i) {
    const std::uint64_t t1 = h + big_sigma1(e) + ch(e, f, g) + round_constants[i] + w[i];
    const std::uint64_t t2 = big_sigma0(a) + maj(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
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


digest compute(std::span<const std::byte> data) noexcept {
  hasher h;
  h.update(data);
  return h.finalize();
}


} // namespace conserv::crypto::sha512
