#pragma once
// SHA-256 (FIPS 180-4). Upload ids are the SHA-256 of the clip, and every chunk carries its own
// (docs/UPLOAD.md section 1). Written here to avoid a crypto library dependency for one hash.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace winnow {

class Sha256 {
 public:
  using Digest = std::array<uint8_t, 32>;
  Sha256();
  void update(const void* data, size_t n);
  Digest finish();  // the object can't be updated afterwards

  static Digest of(const void* data, size_t n);
  static std::string hex(const Digest& d);
  static std::string base64(const Digest& d);

 private:
  void block(const uint8_t* p);
  std::array<uint32_t, 8> h_;
  std::array<uint8_t, 64> buf_{};
  size_t used_ = 0;
  uint64_t total_ = 0;
};

// Lowercase hex SHA-256 of a file's contents; throws on I/O errors.
std::string sha256_file_hex(const std::string& path);

}  // namespace winnow
