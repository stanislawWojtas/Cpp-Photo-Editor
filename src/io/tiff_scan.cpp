// Minimal TIFF/DNG structure walker (implementation unit of rawdev.io).
//
// LibRaw reports "unsupported file" both for files it does not understand at
// all and for known DNGs whose image data uses a codec it cannot decode. To
// tell the user which one it is, this walker reads the Compression tag of
// every IFD. It only follows offsets that lie inside the buffer and caps the
// number of IFDs, so hostile input cannot make it loop or read out of bounds.

module;

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

module rawdev.io;

namespace rawdev::io::detail {

namespace {

constexpr std::uint16_t tag_compression = 259;
constexpr std::uint16_t tag_sub_ifds = 330;
constexpr std::uint16_t type_short = 3;
constexpr std::uint16_t type_long = 4;
constexpr std::uint16_t type_ifd = 13;
constexpr std::size_t entry_size = 12;
constexpr std::size_t max_ifds = 64;
constexpr std::size_t max_entries_per_ifd = 1024;
// Bounds the work queue: a hostile file could otherwise list millions of
// SubIFD offsets (entries per IFD x offsets per entry).
constexpr std::size_t max_pending = 256;

class TiffReader {
 public:
  TiffReader(std::span<const std::byte> bytes, bool little_endian) : bytes_{bytes}, little_endian_{little_endian} {}

  [[nodiscard]] std::optional<std::uint16_t> u16(std::size_t offset) const {
    if (offset > bytes_.size() || bytes_.size() - offset < 2) {
      return std::nullopt;
    }
    const auto b0 = static_cast<std::uint16_t>(bytes_[offset]);
    const auto b1 = static_cast<std::uint16_t>(bytes_[offset + 1]);
    return little_endian_ ? static_cast<std::uint16_t>(b0 | (b1 << 8U)) : static_cast<std::uint16_t>((b0 << 8U) | b1);
  }

  [[nodiscard]] std::optional<std::uint32_t> u32(std::size_t offset) const {
    const auto lo = u16(little_endian_ ? offset : offset + 2);
    const auto hi = u16(little_endian_ ? offset + 2 : offset);
    if (!lo || !hi) {
      return std::nullopt;
    }
    return (static_cast<std::uint32_t>(*hi) << 16U) | *lo;
  }

 private:
  std::span<const std::byte> bytes_;
  bool little_endian_;
};

}  // namespace

std::vector<std::uint16_t> tiff_compressions(std::span<const std::byte> bytes) {
  std::vector<std::uint16_t> result;
  if (bytes.size() < 8) {
    return result;
  }

  bool little_endian = false;
  if (bytes[0] == std::byte{'I'} && bytes[1] == std::byte{'I'}) {
    little_endian = true;
  } else if (bytes[0] != std::byte{'M'} || bytes[1] != std::byte{'M'}) {
    return result;
  }

  const TiffReader reader{bytes, little_endian};
  if (reader.u16(2) != std::uint16_t{42}) {
    return result;
  }

  std::vector<std::uint32_t> pending;
  std::vector<std::uint32_t> visited;
  if (const auto first = reader.u32(4)) {
    pending.push_back(*first);
  }

  while (!pending.empty() && visited.size() < max_ifds) {
    const std::uint32_t ifd = pending.back();
    pending.pop_back();
    if (ifd == 0 || ifd >= bytes.size() || std::ranges::find(visited, ifd) != visited.end()) {
      continue;
    }
    visited.push_back(ifd);

    const auto count = reader.u16(ifd);
    if (!count || *count > max_entries_per_ifd) {
      continue;
    }

    for (std::size_t i = 0; i < *count; ++i) {
      const std::size_t entry = ifd + 2 + (i * entry_size);
      const auto tag = reader.u16(entry);
      const auto type = reader.u16(entry + 2);
      const auto values = reader.u32(entry + 4);
      if (!tag || !type || !values) {
        break;
      }

      if (*tag == tag_compression && *type == type_short) {
        if (const auto value = reader.u16(entry + 8)) {
          result.push_back(*value);
        }
      } else if (*tag == tag_compression && *type == type_long) {
        // TIFF allows LONG as well; compression codes fit in 16 bits.
        if (const auto value = reader.u32(entry + 8); value && *value <= 0xFFFFU) {
          result.push_back(static_cast<std::uint16_t>(*value));
        }
      } else if (*tag == tag_sub_ifds && (*type == type_long || *type == type_ifd)) {
        // A single offset is stored inline; several are stored at an offset.
        std::size_t list = entry + 8;
        if (*values > 1) {
          const auto at = reader.u32(entry + 8);
          if (!at) {
            continue;
          }
          list = *at;
        }
        for (std::uint32_t n = 0; n < *values && n < max_ifds; ++n) {
          if (pending.size() >= max_pending) {
            break;
          }
          if (const auto sub = reader.u32(list + (static_cast<std::size_t>(n) * 4))) {
            pending.push_back(*sub);
          }
        }
      }
    }

    if (const auto next = reader.u32(ifd + 2 + (static_cast<std::size_t>(*count) * entry_size));
        next && pending.size() < max_pending) {
      pending.push_back(*next);
    }
  }
  return result;
}

}  // namespace rawdev::io::detail
