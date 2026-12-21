// SHA-256 known-answer tests (used for calibration provenance).
#include "sha256.hpp"
#include "test_util.hpp"

#include <string>

using namespace actinic;

int main() {
  CHECK(sha256Hex("") ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(sha256Hex("abc") ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  // > one block
  std::string millionA(1000000, 'a');
  CHECK(sha256Hex(millionA) ==
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  std::printf("test_sha256: all checks passed\n");
  return 0;
}
