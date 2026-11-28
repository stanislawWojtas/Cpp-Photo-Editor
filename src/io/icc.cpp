// Hand-built ICC v2 profile for sRGB (implementation unit of rawdev.io).
//
// Layout (ICC.1:2001-04): 128-byte header, tag table, tag data. Tags:
// desc, cprt, wtpt, rXYZ/gXYZ/bXYZ (D50-adapted sRGB primaries) and one
// shared 1024-point tone curve for rTRC/gTRC/bTRC. Everything is big-endian.

module;

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

module rawdev.io;

namespace rawdev::io {

namespace {

class IccWriter {
 public:
  void u8(std::uint8_t v) { bytes_.push_back(std::byte{v}); }
  void u16(std::uint16_t v) {
    u8(static_cast<std::uint8_t>(v >> 8U));
    u8(static_cast<std::uint8_t>(v & 0xFFU));
  }
  void u32(std::uint32_t v) {
    u16(static_cast<std::uint16_t>(v >> 16U));
    u16(static_cast<std::uint16_t>(v & 0xFFFFU));
  }
  void signature(std::string_view four) {
    for (const char c : four) {
      u8(static_cast<std::uint8_t>(c));
    }
  }
  /// s15Fixed16Number.
  void s15f16(double v) { u32(static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(v * 65536.0)))); }
  void xyz(const std::array<double, 3>& v) {
    for (const double c : v) {
      s15f16(c);
    }
  }
  void zeros(std::size_t n) { bytes_.insert(bytes_.end(), n, std::byte{0}); }
  void align4() { zeros((4 - (bytes_.size() % 4)) % 4); }

  void put_u32_at(std::size_t offset, std::uint32_t v) {
    for (std::size_t i = 0; i < 4; ++i) {
      bytes_[offset + i] = std::byte{static_cast<std::uint8_t>((v >> (8U * (3 - i))) & 0xFFU)};
    }
  }

  [[nodiscard]] std::size_t size() const noexcept { return bytes_.size(); }
  [[nodiscard]] std::vector<std::byte> take() && { return std::move(bytes_); }

 private:
  std::vector<std::byte> bytes_;
};

constexpr std::array<double, 3> d50{0.9642, 1.0, 0.8249};
constexpr std::array<double, 3> d65_media_white{0.9505, 1.0, 1.0890};
constexpr std::array<double, 3> red_d50{0.4360747, 0.2225045, 0.0139322};
constexpr std::array<double, 3> green_d50{0.3850649, 0.7168786, 0.0971045};
constexpr std::array<double, 3> blue_d50{0.1430804, 0.0606169, 0.7141733};
constexpr std::size_t curve_points = 1024;

[[nodiscard]] double srgb_decode(double v) {
  return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

}  // namespace

std::vector<std::byte> srgb_icc_profile() {
  IccWriter w;

  // Header.
  w.u32(0);  // profile size, patched at the end
  w.u32(0);  // preferred CMM
  w.u32(0x02100000U);
  w.signature("mntr");
  w.signature("RGB ");
  w.signature("XYZ ");
  constexpr std::array<std::uint16_t, 6> date{2026, 1, 1, 0, 0, 0};
  for (const std::uint16_t v : date) {
    w.u16(v);
  }
  w.signature("acsp");
  w.zeros(4 + 4 + 4 + 4 + 8);  // platform, flags, manufacturer, model, attributes
  w.u32(0);                    // perceptual intent
  w.xyz(d50);                  // PCS illuminant
  w.zeros(4 + 16 + 28);        // creator, profile id, reserved

  // Tag table: signature, offset, size; offsets patched while writing data.
  constexpr std::array<std::string_view, 9> tags{"desc", "cprt", "wtpt", "rXYZ", "gXYZ",
                                                 "bXYZ", "rTRC", "gTRC", "bTRC"};
  w.u32(static_cast<std::uint32_t>(tags.size()));
  const std::size_t table = w.size();
  for (const auto tag : tags) {
    w.signature(tag);
    w.u32(0);
    w.u32(0);
  }
  const auto set_entry = [&](std::size_t index, std::size_t offset, std::size_t size) {
    w.put_u32_at(table + (index * 12) + 4, static_cast<std::uint32_t>(offset));
    w.put_u32_at(table + (index * 12) + 8, static_cast<std::uint32_t>(size));
  };

  // desc (textDescriptionType).
  constexpr std::string_view description = "sRGB IEC61966-2.1 (RawDev)";
  std::size_t start = w.size();
  w.signature("desc");
  w.zeros(4);
  w.u32(static_cast<std::uint32_t>(description.size() + 1));
  w.signature(description);
  w.u8(0);
  w.zeros(4 + 4 + 2 + 1 + 67);  // empty Unicode and ScriptCode descriptions
  set_entry(0, start, w.size() - start);
  w.align4();

  // cprt (textType).
  constexpr std::string_view copyright = "No copyright, use freely";
  start = w.size();
  w.signature("text");
  w.zeros(4);
  w.signature(copyright);
  w.u8(0);
  set_entry(1, start, w.size() - start);
  w.align4();

  // XYZ tags.
  const std::array<std::array<double, 3>, 4> xyz_values{d65_media_white, red_d50, green_d50, blue_d50};
  for (std::size_t i = 0; i < xyz_values.size(); ++i) {
    start = w.size();
    w.signature("XYZ ");
    w.zeros(4);
    w.xyz(xyz_values[i]);
    set_entry(2 + i, start, w.size() - start);
  }

  // One tone curve shared by the three TRC tags.
  start = w.size();
  w.signature("curv");
  w.zeros(4);
  w.u32(static_cast<std::uint32_t>(curve_points));
  for (std::size_t i = 0; i < curve_points; ++i) {
    const double linear = srgb_decode(static_cast<double>(i) / (curve_points - 1));
    w.u16(static_cast<std::uint16_t>(std::lround(linear * 65535.0)));
  }
  const std::size_t curve_size = w.size() - start;
  for (std::size_t i = 6; i < 9; ++i) {
    set_entry(i, start, curve_size);
  }
  w.align4();

  w.put_u32_at(0, static_cast<std::uint32_t>(w.size()));
  return std::move(w).take();
}

}  // namespace rawdev::io
