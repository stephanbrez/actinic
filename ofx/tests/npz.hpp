#ifndef ACTINIC_TEST_NPZ_H
#define ACTINIC_TEST_NPZ_H

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace actinic {

struct NpyArray {
  std::vector<size_t> shape;
  std::vector<float> data;
};

bool loadNpz(const std::string &path, std::map<std::string, NpyArray> &out,
             std::string *err);

// Streaming reader: parses the central directory once, then materializes
// members one at a time on read(). The real-scan goldens exceed RAM when
// loaded wholesale, so the differential runner reads per case.
class NpzReader {
public:
  bool open(const std::string &path, std::string *err);
  bool read(const std::string &key, NpyArray &out, std::string *err);
  bool has(const std::string &key) const;

private:
  struct Entry {
    uint16_t method = 0;
    uint64_t csize = 0;
    uint64_t usize = 0;
    uint64_t dataOff = 0;
  };
  std::ifstream file_;
  std::map<std::string, Entry> entries_;
};

}

#endif
