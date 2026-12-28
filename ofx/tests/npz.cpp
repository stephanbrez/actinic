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
uint64_t rd64(const uint8_t *p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
  return v;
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

// Central-directory entry as stored (32-bit slots; zip64 extras resolved below).
struct RawEntry {
  uint16_t method = 0;
  uint64_t csize = 0;
  uint64_t usize = 0;
  uint64_t localOff = 0;
};

// Walks the central directory buffer; resolves zip64 extra fields (id 0x0001)
// for any 0xFFFFFFFF csize/usize/localOff (payload field order per the zip
// appnote: original size, compressed size, relative header offset).
bool parseCentralDir(const uint8_t *cd, size_t cdLen, size_t entryCount,
                     std::map<std::string, RawEntry> &out, std::string *err) {
  size_t pos = 0;
  for (size_t i = 0; i < entryCount; ++i) {
    if (pos + 46 > cdLen) return (*err = "truncated central directory"), false;
    if (rd32(cd + pos) != 0x02014b50u)
      return (*err = "bad central directory signature"), false;
    if (rd16(cd + pos + 8) & 0x1u)
      return (*err = "encrypted members are not supported"), false;
    const uint16_t method = rd16(cd + pos + 10);
    uint64_t csize = rd32(cd + pos + 20);
    uint64_t usize = rd32(cd + pos + 24);
    const uint16_t nameLen = rd16(cd + pos + 28);
    const uint16_t extraLen = rd16(cd + pos + 30);
    const uint16_t commentLen = rd16(cd + pos + 32);
    uint64_t localOff = rd32(cd + pos + 42);
    const uint8_t *extra = cd + pos + 46 + nameLen;
    if (pos + 46 + static_cast<size_t>(nameLen) + extraLen + commentLen > cdLen)
      return (*err = "truncated central directory entry"), false;
    const std::string name(reinterpret_cast<const char *>(cd + pos + 46), nameLen);
    pos += 46 + static_cast<size_t>(nameLen) + extraLen + commentLen;
    if (method != 0 && method != 8)
      return (*err = "unsupported zip method " + std::to_string(method)), false;

    size_t e = 0;
    while (e + 4 <= extraLen) {
      const uint16_t id = rd16(extra + e);
      const uint16_t sz = rd16(extra + e + 2);
      if (e + 4 + static_cast<size_t>(sz) > extraLen)
        return (*err = "malformed zip extra field"), false;
      if (id == 0x0001) {
        const uint8_t *q = extra + e + 4;
        const uint8_t *end = extra + e + 4 + sz;
        auto take8 = [&](uint64_t &dst) {
          if (q + 8 > end) return false;
          dst = rd64(q);
          q += 8;
          return true;
        };
        if (usize == 0xFFFFFFFFu && !take8(usize))
          return (*err = "malformed zip64 extra"), false;
        if (csize == 0xFFFFFFFFu && !take8(csize))
          return (*err = "malformed zip64 extra"), false;
        if (localOff == 0xFFFFFFFFu && !take8(localOff))
          return (*err = "malformed zip64 extra"), false;
      }
      e += 4 + static_cast<size_t>(sz);
    }
    out[name] = RawEntry{method, csize, usize, localOff};
  }
  return true;
}

// End-of-central-directory record (sig 0x06054b50): scan the last 64 KiB + 22.
// eocdPos is the record's offset inside the given buffer (the zip64 locator
// ends exactly there).
bool findEocd(const uint8_t *p, size_t n, size_t &cdOff, size_t &cdSize,
              size_t &entryCount, size_t &eocdPos) {
  if (n < 22) return false;
  const size_t maxBack = std::min<size_t>(n, 22 + 65535);
  for (size_t back = 0; back <= maxBack - 22; ++back) {
    const size_t pos = n - 22 - back;
    if (rd32(p + pos) != 0x06054b50u) continue;
    entryCount = rd16(p + pos + 10);
    cdSize = rd32(p + pos + 12);
    cdOff = rd32(p + pos + 16);
    eocdPos = pos;
    return true;
  }
  return false;
}

// Resolves the zip64 end-of-central-directory placeholders via the 20-byte
// locator that ends at eocdPos and the 56-byte zip64 EOCD record it points to.
// getRecord reads 56 bytes at an absolute file offset into dst.
template <typename Fn>
bool resolveZip64(const uint8_t *tail, size_t tailLen, size_t eocdPos, Fn getRecord,
                  size_t &cdOff, size_t &cdSize, size_t &entries, std::string *err) {
  if (eocdPos < 20 || rd32(tail + eocdPos - 20) != 0x07064b50u)
    return (*err = "zip64 locator missing"), false;
  const uint64_t recOff = rd64(tail + eocdPos - 20 + 8);
  std::vector<uint8_t> rec(56);
  if (!getRecord(recOff, rec)) return (*err = "zip64 EOCD unreadable"), false;
  if (rd32(rec.data()) != 0x06064b50u)
    return (*err = "bad zip64 EOCD signature"), false;
  entries = static_cast<size_t>(rd64(rec.data() + 32));
  cdSize = static_cast<size_t>(rd64(rec.data() + 40));
  cdOff = static_cast<size_t>(rd64(rec.data() + 48));
  return true;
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
  size_t cdOff = 0, cdSize = 0, entries = 0, eocdPos = 0;
  if (!findEocd(p, n, cdOff, cdSize, entries, eocdPos))
    return (*err = "no zip central directory"), false;
  if (cdOff == 0xFFFFFFFFu || cdSize == 0xFFFFFFFFu || entries == 0xFFFFu) {
    if (!resolveZip64(p, n, eocdPos,
                      [&](uint64_t off, std::vector<uint8_t> &dst) {
                        if (off + dst.size() > n) return false;
                        std::memcpy(dst.data(), p + off, dst.size());
                        return true;
                      },
                      cdOff, cdSize, entries, err))
      return false;
  }
  if (cdOff + cdSize > n) return (*err = "central directory out of range"), false;

  std::map<std::string, RawEntry> raw;
  if (!parseCentralDir(p + cdOff, cdSize, entries, raw, err)) return false;

  for (const auto &kv : raw) {
    const RawEntry &e = kv.second;
    if (e.localOff + 30 > n) return (*err = "bad local header offset"), false;
    if (rd32(p + e.localOff) != 0x04034b50u)
      return (*err = "bad local header signature"), false;
    const uint16_t lNameLen = rd16(p + e.localOff + 26);
    const uint16_t lExtraLen = rd16(p + e.localOff + 28);
    const size_t dataOff = static_cast<size_t>(e.localOff) + 30 + lNameLen + lExtraLen;
    if (dataOff + e.csize > n) return (*err = "truncated zip member"), false;
    const std::string &name = kv.first;
    if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".npy") != 0) continue;
    std::vector<uint8_t> rawBytes;
    const uint8_t *npy = p + dataOff;
    size_t npyLen = static_cast<size_t>(e.usize);
    if (e.method == 8) {
      if (!inflateRaw(p + dataOff, static_cast<size_t>(e.csize), rawBytes, npyLen))
        return (*err = "deflate failed for " + name), false;
      npy = rawBytes.data();
    }
    NpyArray arr;
    if (!parseNpy(npy, npyLen, arr, err)) return false;
    out[name.substr(0, name.size() - 4)] = std::move(arr);
  }
  if (out.empty()) return (*err = "no .npy members found"), false;
  return true;
}

bool NpzReader::open(const std::string &path, std::string *err) {
  file_.open(path, std::ios::binary);
  if (!file_) return (*err = "cannot open " + path), false;
  file_.seekg(0, std::ios::end);
  const std::streamoff end = file_.tellg();
  if (end < 0) return (*err = "cannot size " + path), false;
  const size_t n = static_cast<size_t>(end);
  const size_t tailLen = std::min<size_t>(n, 22 + 65535);
  std::vector<uint8_t> tail(tailLen);
  file_.seekg(static_cast<std::streamoff>(n - tailLen));
  if (!file_.read(reinterpret_cast<char *>(tail.data()), static_cast<std::streamsize>(tailLen)))
    return (*err = "cannot read zip tail"), false;

  size_t cdOff = 0, cdSize = 0, entries = 0, eocdPos = 0;
  if (!findEocd(tail.data(), tailLen, cdOff, cdSize, entries, eocdPos))
    return (*err = "no zip central directory"), false;
  auto getRecord = [&](uint64_t off, std::vector<uint8_t> &dst) {
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(off));
    return static_cast<bool>(
        file_.read(reinterpret_cast<char *>(dst.data()), static_cast<std::streamsize>(dst.size())));
  };
  if (cdOff == 0xFFFFFFFFu || cdSize == 0xFFFFFFFFu || entries == 0xFFFFu) {
    if (!resolveZip64(tail.data(), tailLen, eocdPos, getRecord, cdOff, cdSize, entries, err))
      return false;
  }
  if (cdOff + cdSize > n) return (*err = "central directory out of range"), false;

  std::vector<uint8_t> cd(static_cast<size_t>(cdSize));
  if (!getRecord(cdOff, cd)) return (*err = "cannot read central directory"), false;
  std::map<std::string, RawEntry> raw;
  if (!parseCentralDir(cd.data(), cd.size(), entries, raw, err)) return false;

  for (const auto &kv : raw) {
    RawEntry e = kv.second;
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(e.localOff));
    uint8_t lh[30];
    if (!file_.read(reinterpret_cast<char *>(lh), sizeof(lh)))
      return (*err = "bad local header offset"), false;
    if (rd32(lh) != 0x04034b50u) return (*err = "bad local header signature"), false;
    const uint16_t lNameLen = rd16(lh + 26);
    const uint16_t lExtraLen = rd16(lh + 28);
    // Only .npy members, keyed without the suffix like loadNpz's map keys.
    const std::string &name = kv.first;
    if (name.size() <= 4 || name.compare(name.size() - 4, 4, ".npy") != 0) continue;
    entries_[name.substr(0, name.size() - 4)] =
        Entry{e.method, e.csize, e.usize, e.localOff + 30 + lNameLen + lExtraLen};
  }
  if (entries_.empty()) return (*err = "no zip members found"), false;
  return true;
}

bool NpzReader::read(const std::string &key, NpyArray &out, std::string *err) {
  const auto it = entries_.find(key);
  if (it == entries_.end()) return (*err = "missing member " + key), false;
  const Entry &e = it->second;
  std::vector<uint8_t> rawBytes(static_cast<size_t>(e.csize));
  file_.clear();
  file_.seekg(static_cast<std::streamoff>(e.dataOff));
  if (!file_.read(reinterpret_cast<char *>(rawBytes.data()), static_cast<std::streamsize>(e.csize)))
    return (*err = "truncated zip member " + key), false;
  std::vector<uint8_t> inflated;
  const uint8_t *npy = rawBytes.data();
  size_t npyLen = static_cast<size_t>(e.usize);
  if (e.method == 8) {
    if (!inflateRaw(rawBytes.data(), rawBytes.size(), inflated, npyLen))
      return (*err = "deflate failed for " + key), false;
    npy = inflated.data();
  }
  return parseNpy(npy, npyLen, out, err);
}

bool NpzReader::has(const std::string &key) const { return entries_.count(key) != 0; }

} // namespace actinic
