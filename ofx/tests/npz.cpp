#include "npz.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <zlib.h>

namespace actinic {

namespace {

uint16_t rd16(const uint8_t *p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
uint32_t rd32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool inflateRaw(const uint8_t *src, size_t srcLen, std::vector<uint8_t> &dst,
                size_t expectedLen) {
  dst.resize(expectedLen);
  z_stream zs{};
  // ZIP deflate = raw deflate stream.
  if (inflateInit2(&zs, -15) != Z_OK) return false;
  zs.next_in = const_cast<uint8_t *>(src);
  zs.avail_in = static_cast<uInt>(srcLen);
  zs.next_out = dst.data();
  zs.avail_out = static_cast<uInt>(dst.size());
  const int rc = inflate(&zs, Z_FINISH);
  const bool ok = rc == Z_STREAM_END && zs.avail_out == 0;
  inflateEnd(&zs);
  return ok;
}

// Parses an .npy v1/v2 header for '<f4' C-order arrays.
bool parseNpy(const uint8_t *data, size_t len, NpyArray &out, std::string *err) {
  if (len < 10 || std::memcmp(data, "\x93NUMPY", 6) != 0) {
    *err = "not an .npy member";
    return false;
  }
  const unsigned major = data[6];
  size_t headerLen = 0;
  size_t headerOff = 0;
  if (major == 1) {
    headerLen = rd16(data + 8);
    headerOff = 10;
  } else if (major == 2) {
    if (len < 12) return (*err = "truncated .npy v2 header"), false;
    headerLen = rd32(data + 8);
    headerOff = 12;
  } else {
    *err = "unsupported .npy version";
    return false;
  }
  if (headerOff + headerLen > len) {
    *err = "truncated .npy header";
    return false;
  }
  const std::string header(reinterpret_cast<const char *>(data + headerOff), headerLen);
  const size_t descr = header.find("'descr'");
  if (descr == std::string::npos ||
      header.find("'<f4'", descr) == std::string::npos) {
    *err = "only '<f4' arrays are supported";
    return false;
  }
  if (header.find("'fortran_order': True") != std::string::npos) {
    *err = "fortran-order arrays are not supported";
    return false;
  }
  const size_t shapePos = header.find("'shape'");
  if (shapePos == std::string::npos) {
    *err = "no shape in .npy header";
    return false;
  }
  out.shape.clear();
  size_t i = header.find('(', shapePos);
  if (i == std::string::npos) return (*err = "malformed shape"), false;
  for (++i; i < header.size() && header[i] != ')';) {
    while (i < header.size() && (header[i] == ' ' || header[i] == ',')) ++i;
    if (i >= header.size() || header[i] == ')') break;
    size_t num = i;
    while (i < header.size() && header[i] >= '0' && header[i] <= '9') ++i;
    if (num == i) return (*err = "malformed shape"), false;
    out.shape.push_back(static_cast<size_t>(std::stoul(header.substr(num, i - num))));
  }
  size_t count = 1;
  for (size_t d : out.shape) count *= d;
  const size_t dataOff = headerOff + headerLen;
  if (dataOff + count * 4 > len) {
    *err = "truncated .npy data";
    return false;
  }
  out.data.resize(count);
  std::memcpy(out.data.data(), data + dataOff, count * 4);
  return true;
}

// End-of-central-directory record (sig 0x06054b50): scan the last 64 KiB + 22.
bool findEocd(const uint8_t *p, size_t n, size_t &cdOff, size_t &cdSize,
              size_t &entryCount) {
  if (n < 22) return false;
  const size_t maxBack = std::min<size_t>(n, 22 + 65535);
  for (size_t back = 0; back <= maxBack - 22; ++back) {
    const size_t pos = n - 22 - back;
    if (rd32(p + pos) != 0x06054b50u) continue;
    entryCount = rd16(p + pos + 10);
    cdSize = rd32(p + pos + 12);
    cdOff = rd32(p + pos + 16);
    return true;
  }
  return false;
}

} // namespace

bool loadNpz(const std::string &path, std::map<std::string, NpyArray> &out,
             std::string *err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return (*err = "cannot open " + path), false;
  std::stringstream ss;
  ss << f.rdbuf();
  const std::string blob = ss.str();
  const uint8_t *p = reinterpret_cast<const uint8_t *>(blob.data());
  const size_t n = blob.size();

  // Members are addressed via the central directory: numpy writes streaming
  // entries (flag bit 3), so local headers carry no usable sizes.
  size_t cdOff = 0, cdSize = 0, entries = 0;
  if (!findEocd(p, n, cdOff, cdSize, entries))
    return (*err = "no zip central directory"), false;
  if (cdOff + cdSize > n) return (*err = "central directory out of range"), false;

  size_t pos = cdOff;
  for (size_t i = 0; i < entries; ++i) {
    if (pos + 46 > n) return (*err = "truncated central directory"), false;
    if (rd32(p + pos) != 0x02014b50u)
      return (*err = "bad central directory signature"), false;
    const uint16_t flags = rd16(p + pos + 8);
    const uint16_t method = rd16(p + pos + 10);
    const uint32_t csize = rd32(p + pos + 20);
    const uint32_t usize = rd32(p + pos + 24);
    const uint16_t nameLen = rd16(p + pos + 28);
    const uint16_t extraLen = rd16(p + pos + 30);
    const uint16_t commentLen = rd16(p + pos + 32);
    const uint32_t localOff = rd32(p + pos + 42);
    if (pos + 46 + nameLen + extraLen + commentLen > cdOff + cdSize)
      return (*err = "truncated central directory entry"), false;
    const std::string name(reinterpret_cast<const char *>(p + pos + 46), nameLen);
    pos += 46 + nameLen + extraLen + commentLen; // next entry

    if (usize == 0xFFFFFFFFu || csize == 0xFFFFFFFFu || localOff == 0xFFFFFFFFu)
      return (*err = "zip64 archives are not supported"), false;
    if (localOff + 30 > n) return (*err = "bad local header offset"), false;
    if (rd32(p + localOff) != 0x04034b50u)
      return (*err = "bad local header signature"), false;
    const uint16_t lNameLen = rd16(p + localOff + 26);
    const uint16_t lExtraLen = rd16(p + localOff + 28);
    const size_t dataOff = localOff + 30 + lNameLen + lExtraLen;
    if (dataOff + csize > n) return (*err = "truncated zip member"), false;

    if (flags & 0x1u) return (*err = "encrypted members are not supported"), false;
    std::vector<uint8_t> raw;
    const uint8_t *npy = p + dataOff;
    size_t npyLen = usize;
    if (method == 8) {
      if (!inflateRaw(p + dataOff, csize, raw, usize))
        return (*err = "deflate failed for " + name), false;
      npy = raw.data();
    } else if (method != 0) {
      return (*err = "unsupported zip method " + std::to_string(method)), false;
    }
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".npy") == 0) {
      NpyArray arr;
      if (!parseNpy(npy, npyLen, arr, err)) return false;
      out[name.substr(0, name.size() - 4)] = std::move(arr);
    }
  }
  if (out.empty()) return (*err = "no .npy members found"), false;
  return true;
}

} // namespace actinic
