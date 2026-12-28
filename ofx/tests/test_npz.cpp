// npz reader unit tests: classic and zip64 archives, stored + deflate members,
// NpzReader streaming, and the structural failure paths. Archives are built by
// hand (the reader must not depend on numpy being present at test time).
#include "npz.hpp"
#include "test_util.hpp"

#include <cstdint>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <zlib.h>

using namespace actinic;

namespace {

void put16(std::vector<uint8_t> &v, uint16_t x) {
  v.push_back(uint8_t(x)); v.push_back(uint8_t(x >> 8));
}
void put32(std::vector<uint8_t> &v, uint32_t x) {
  for (int i = 0; i < 4; ++i) v.push_back(uint8_t(x >> (8 * i)));
}
void put64(std::vector<uint8_t> &v, uint64_t x) {
  for (int i = 0; i < 8; ++i) v.push_back(uint8_t(x >> (8 * i)));
}

// Minimal .npy v1 bytes for a float32 C-order array of the given shape.
std::vector<uint8_t> npyBytes(const std::vector<size_t> &shape) {
  std::string hdr = "{'descr': '<f4', 'fortran_order': False, 'shape': (";
  for (size_t i = 0; i < shape.size(); ++i) hdr += std::to_string(shape[i]) + (i + 1 < shape.size() ? ", " : "");
  hdr += shape.size() == 1 ? ",), }" : "), }";
  while ((10 + hdr.size()) % 64 != 0) hdr += ' ';
  hdr.back() = '\n';
  std::vector<uint8_t> v;
  for (char c : std::string("\x93NUMPY\x01\x00", 8)) v.push_back(uint8_t(c));
  put16(v, uint16_t(hdr.size()));
  for (char c : hdr) v.push_back(uint8_t(c));
  size_t count = 1;
  for (size_t d : shape) count *= d;
  for (size_t i = 0; i < count; ++i) {
    const float f = float(i) + 1000.0f;
    uint32_t bits;
    std::memcpy(&bits, &f, sizeof(bits));
    put32(v, bits);
  }
  return v;
}

std::vector<uint8_t> deflateBytes(const std::vector<uint8_t> &src) {
  z_stream zs{};
  CHECK(deflateInit2(&zs, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
  std::vector<uint8_t> dst(deflateBound(&zs, static_cast<uInt>(src.size())));
  zs.next_in = const_cast<uint8_t *>(src.data());
  zs.avail_in = static_cast<uInt>(src.size());
  zs.next_out = dst.data();
  zs.avail_out = static_cast<uInt>(dst.size());
  CHECK(deflate(&zs, Z_FINISH) == Z_STREAM_END);
  dst.resize(dst.size() - zs.avail_out);
  deflateEnd(&zs);
  return dst;
}

struct Member {
  std::string name;      // includes ".npy"
  std::vector<uint8_t> payload; // the .npy bytes (stored form)
  bool deflate = false;
  bool zip64Sizes = false;   // csize/usize via zip64 extra
  bool zip64Offset = false;  // local offset via zip64 extra
  bool zip64Eocd = false;    // archive carries a zip64 EOCD
};

// Builds a zip archive from the members (classic EOCD, or zip64 EOCD when any
// member requests it). Returns the archive bytes.
std::vector<uint8_t> buildZip(const std::vector<Member> &members) {
  std::vector<uint8_t> z, cd;
  bool anyZip64 = false;
  for (const Member &m : members) {
    const uint32_t localOff = uint32_t(z.size());
    const std::vector<uint8_t> body = m.deflate ? deflateBytes(m.payload) : m.payload;
    const uint32_t csize = uint32_t(body.size()), usize = uint32_t(m.payload.size());
    anyZip64 = anyZip64 || m.zip64Sizes || m.zip64Offset || m.zip64Eocd;
    put32(z, 0x04034b50u); put16(z, 20); put16(z, 0); put16(z, m.deflate ? 8 : 0);
    put16(z, 0); put16(z, 0); put32(z, 0);
    put32(z, m.zip64Sizes ? 0xFFFFFFFFu : csize);
    put32(z, m.zip64Sizes ? 0xFFFFFFFFu : usize);
    put16(z, uint16_t(m.name.size())); put16(z, 0);
    z.insert(z.end(), m.name.begin(), m.name.end());
    z.insert(z.end(), body.begin(), body.end());

    std::vector<uint8_t> extra;
    if (m.zip64Sizes) {
      put16(extra, 0x0001); put16(extra, 16);
      put64(extra, usize); put64(extra, csize);
    }
    if (m.zip64Offset) {
      put16(extra, 0x0001); put16(extra, 8);
      put64(extra, localOff);
    }
    put32(cd, 0x02014b50u); put16(cd, 20); put16(cd, 20);
    put16(cd, 0); put16(cd, m.deflate ? 8 : 0); put16(cd, 0); put16(cd, 0);
    put32(cd, 0);
    put32(cd, m.zip64Sizes ? 0xFFFFFFFFu : csize);
    put32(cd, m.zip64Sizes ? 0xFFFFFFFFu : usize);
    put16(cd, uint16_t(m.name.size())); put16(cd, uint16_t(extra.size())); put16(cd, 0);
    put16(cd, 0); put16(cd, 0); put32(cd, 0);
    put32(cd, m.zip64Offset ? 0xFFFFFFFFu : localOff);
    cd.insert(cd.end(), m.name.begin(), m.name.end());
    cd.insert(cd.end(), extra.begin(), extra.end());
  }
  const uint32_t cdOff = uint32_t(z.size());
  const uint32_t cdSize = uint32_t(cd.size());
  const uint16_t count = uint16_t(members.size());
  z.insert(z.end(), cd.begin(), cd.end());
  if (anyZip64) {
    // Spec layout: central directory, then the zip64 EOCD record (56 bytes) +
    // its locator (20 bytes), then the classic EOCD with placeholders.
    const uint64_t recOff = z.size();
    put32(z, 0x06064b50u); put64(z, 44); put16(z, 45); put16(z, 45);
    put32(z, 0); put32(z, 0);
    put64(z, members.size()); put64(z, members.size());
    put64(z, cdSize); put64(z, cdOff);
    put32(z, 0x07064b50u); put32(z, 0); put64(z, recOff); put32(z, 1);
  }
  put32(z, 0x06054b50u); put16(z, 0); put16(z, 0);
  put16(z, anyZip64 ? 0xFFFFu : count); put16(z, anyZip64 ? 0xFFFFu : count);
  put32(z, anyZip64 ? 0xFFFFFFFFu : cdSize);
  put32(z, anyZip64 ? 0xFFFFFFFFu : cdOff);
  put16(z, 0);
  return z;
}

void writeFile(const std::string &path, const std::vector<uint8_t> &bytes) {
  std::ofstream f(path, std::ios::binary);
  CHECK(static_cast<bool>(f));
  f.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
  CHECK(static_cast<bool>(f));
}


bool expectKey(const std::map<std::string, NpyArray> &npz, const char *key,
               const std::vector<size_t> &shape) {
  const auto it = npz.find(key);
  if (it == npz.end()) return false;
  if (it->second.shape != shape) return false;
  for (size_t i = 0; i < it->second.data.size(); ++i)
    if (it->second.data[i] != float(i) + 1000.0f) return false;
  return true;
}

} // namespace

int main() {
  const std::string dir =
      (std::filesystem::temp_directory_path() / "actinic_npz_test").string();
  std::filesystem::create_directories(dir);

  const std::vector<uint8_t> a = npyBytes({2, 3});
  const std::vector<uint8_t> b = npyBytes({4});

  // Classic stored + deflate archive.
  {
    const std::string path = dir + "/npz_classic.npz";
    writeFile(path, buildZip({
                        {"a.npy", a, false, false, false, false},
                        {"b.npy", b, true, false, false, false},
                        {"note.txt", {'h', 'i'}, false, false, false, false},
                    }));
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(loadNpz(path, npz, &err));
    CHECK(expectKey(npz, "a", {2, 3}));
    CHECK(expectKey(npz, "b", {4}));
    CHECK(npz.size() == 2); // non-.npy member ignored

    NpzReader r;
    CHECK(r.open(path, &err));
    CHECK(r.has("a") && r.has("b") && !r.has("note.txt"));
    NpyArray arr;
    CHECK(r.read("b", arr, &err));
    CHECK(expectKey({{"b", arr}}, "b", {4}));
    CHECK(!r.read("missing", arr, &err));
  }

  // Zip64: forced sizes, forced offset, zip64 EOCD.
  {
    const std::string path = dir + "/npz_zip64.npz";
    writeFile(path, buildZip({
                        {"a.npy", a, false, true, false, false},
                        {"b.npy", b, false, false, true, true},
                    }));
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(loadNpz(path, npz, &err));
    CHECK(expectKey(npz, "a", {2, 3}));
    CHECK(expectKey(npz, "b", {4}));
    NpzReader r;
    CHECK(r.open(path, &err));
    NpyArray arr;
    CHECK(r.read("a", arr, &err));
    CHECK(expectKey({{"a", arr}}, "a", {2, 3}));
    CHECK(r.read("b", arr, &err));
    CHECK(expectKey({{"b", arr}}, "b", {4}));
  }

  // Failure paths: bad dtype, truncated member, no npy members, missing file.
  {
    std::vector<uint8_t> bad = a;
    std::memcpy(bad.data() + 20, "'<f8'", 5); // the descr value in the header
    const std::string path = dir + "/npz_bad.npz";
    writeFile(path, buildZip({{"a.npy", bad, false, false, false, false}}));
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(!loadNpz(path, npz, &err));
    CHECK(err.find("'<f4'") != std::string::npos);
  }
  {
    const std::string path = dir + "/npz_trunc.npz";
    std::vector<uint8_t> z = buildZip({{"a.npy", a, false, false, false, false}});
    z.resize(z.size() - 5);
    writeFile(path, z);
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(!loadNpz(path, npz, &err));
  }
  {
    const std::string path = dir + "/npz_empty.npz";
    writeFile(path, buildZip({{"note.txt", {'x'}, false, false, false, false}}));
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(!loadNpz(path, npz, &err));
    CHECK(err == "no .npy members found");
  }
  {
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(!loadNpz(dir + "/npz_missing.npz", npz, &err));
  }

  // A real numpy-written archive must still load: fixtures/phase2 goldens when
  // the fixture dir is available (ctest provides it).
  if (const char *fd = std::getenv("ACTINIC_FIXTURE_DIR"); fd && *fd) {
    std::map<std::string, NpyArray> npz;
    std::string err;
    CHECK(loadNpz(std::string(fd) + "/goldens.npz", npz, &err));
    CHECK(npz.count("edge_values_input") == 1);
  }
  return 0;
}
