#include "json.hpp"

#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace actinic {
namespace {

constexpr int kMaxNesting = 64;

struct Cursor {
  const char *p;
  const char *end;
  size_t line = 1;
};

[[noreturn]] void fail(const Cursor &c, const std::string &msg) { throw JsonError(msg, c.line); }

void skipWs(Cursor &c) {
  while (c.p < c.end) {
    if (*c.p == '\n') { ++c.line; ++c.p; }
    else if (*c.p == ' ' || *c.p == '\t' || *c.p == '\r') ++c.p;
    else break;
  }
}

char peek(Cursor &c) {
  if (c.p >= c.end) fail(c, "unexpected end of input");
  return *c.p;
}

void expect(Cursor &c, char ch) {
  if (c.p >= c.end || *c.p != ch)
    fail(c, std::string("expected '") + ch + "' but found '" +
                (c.p < c.end ? std::string(1, *c.p) : std::string("end of input")) + "'");
  ++c.p;
}

void appendUtf8(std::string &out, unsigned cp) {
  if (cp < 0x80) out.push_back(static_cast<char>(cp));
  else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

unsigned hex4(Cursor &c) {
  unsigned v = 0;
  for (int i = 0; i < 4; ++i) {
    if (c.p >= c.end) fail(c, "truncated \\u escape");
    char ch = *c.p++;
    v <<= 4;
    if (ch >= '0' && ch <= '9') v |= static_cast<unsigned>(ch - '0');
    else if (ch >= 'a' && ch <= 'f') v |= static_cast<unsigned>(ch - 'a' + 10);
    else if (ch >= 'A' && ch <= 'F') v |= static_cast<unsigned>(ch - 'A' + 10);
    else fail(c, "invalid hex digit in \\u escape");
  }
  return v;
}

std::string parseString(Cursor &c) {
  expect(c, '"');
  std::string out;
  while (true) {
    if (c.p >= c.end) fail(c, "unterminated string");
    unsigned char ch = static_cast<unsigned char>(*c.p);
    if (ch == '"') { ++c.p; return out; }
    if (ch == '\\') {
      ++c.p;
      if (c.p >= c.end) fail(c, "truncated escape sequence");
      char e = *c.p++;
      switch (e) {
      case '"': out.push_back('"'); break;
      case '\\': out.push_back('\\'); break;
      case '/': out.push_back('/'); break;
      case 'b': out.push_back('\b'); break;
      case 'f': out.push_back('\f'); break;
      case 'n': out.push_back('\n'); break;
      case 'r': out.push_back('\r'); break;
      case 't': out.push_back('\t'); break;
      case 'u': {
        unsigned cp = hex4(c);
        if (cp >= 0xD800 && cp <= 0xDBFF) { // high surrogate needs a low one
          if (c.p + 1 < c.end && c.p[0] == '\\' && c.p[1] == 'u') {
            c.p += 2;
            unsigned lo = hex4(c);
            if (lo < 0xDC00 || lo > 0xDFFF) fail(c, "unpaired surrogate in \\u escape");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else fail(c, "unpaired surrogate in \\u escape");
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) fail(c, "unpaired surrogate in \\u escape");
        appendUtf8(out, cp);
        break;
      }
      default: fail(c, std::string("invalid escape character '\\") + e + "'");
      }
      continue;
    }
    if (ch < 0x20) fail(c, "unescaped control character in string");
    out.push_back(static_cast<char>(ch));
    ++c.p;
  }
}

double parseNumber(Cursor &c) {
  const char *start = c.p;
  if (c.p < c.end && *c.p == '-') ++c.p;
  // Detect the common non-finite literals so the error names the cause.
  if (c.p < c.end && (*c.p == 'N' || *c.p == 'I')) {
    std::string tok;
    while (c.p < c.end && (isalpha(static_cast<unsigned char>(*c.p)) || *c.p == '+')) tok.push_back(*c.p++);
    fail(c, "non-finite number literal '" + tok + "' is not valid JSON");
  }
  if (c.p >= c.end || !isdigit(static_cast<unsigned char>(*c.p)))
    fail(c, "invalid number");
  if (*c.p == '0') { ++c.p; if (c.p < c.end && isdigit(static_cast<unsigned char>(*c.p))) fail(c, "leading zeros are not valid JSON"); }
  else while (c.p < c.end && isdigit(static_cast<unsigned char>(*c.p))) ++c.p;
  if (c.p < c.end && *c.p == '.') {
    ++c.p;
    if (c.p >= c.end || !isdigit(static_cast<unsigned char>(*c.p))) fail(c, "digit expected after decimal point");
    while (c.p < c.end && isdigit(static_cast<unsigned char>(*c.p))) ++c.p;
  }
  if (c.p < c.end && (*c.p == 'e' || *c.p == 'E')) {
    ++c.p;
    if (c.p < c.end && (*c.p == '+' || *c.p == '-')) ++c.p;
    if (c.p >= c.end || !isdigit(static_cast<unsigned char>(*c.p))) fail(c, "digit expected in exponent");
    while (c.p < c.end && isdigit(static_cast<unsigned char>(*c.p))) ++c.p;
  }
  std::string tok(start, static_cast<size_t>(c.p - start));
  errno = 0;
  char *endp = nullptr;
  double v = strtod(tok.c_str(), &endp);
  if (endp != tok.c_str() + tok.size()) fail(c, "number conversion failed");
  if (errno == ERANGE) {
    if (std::isinf(v)) fail(c, "number overflow: '" + tok + "' is out of double range");
    // Underflow to zero is accepted; bounds checks apply later.
  }
  return v;
}

Json parseValue(Cursor &c, int depth);

Json parseObject(Cursor &c, int depth) {
  Json v;
  v.type = JsonType::Object;
  expect(c, '{');
  skipWs(c);
  if (peek(c) == '}') { ++c.p; return v; }
  while (true) {
    skipWs(c);
    std::string key = parseString(c);
    for (const auto &kv : v.obj)
      if (kv.first == key) fail(c, "duplicate key '" + key + "'");
    skipWs(c);
    expect(c, ':');
    skipWs(c);
    v.obj.emplace_back(std::move(key), parseValue(c, depth));
    skipWs(c);
    if (peek(c) == ',') { ++c.p; continue; }
    expect(c, '}');
    return v;
  }
}

Json parseArray(Cursor &c, int depth) {
  Json v;
  v.type = JsonType::Array;
  expect(c, '[');
  skipWs(c);
  if (peek(c) == ']') { ++c.p; return v; }
  while (true) {
    skipWs(c);
    v.arr.push_back(parseValue(c, depth));
    skipWs(c);
    if (peek(c) == ',') { ++c.p; continue; }
    expect(c, ']');
    return v;
  }
}

Json parseValue(Cursor &c, int depth) {
  if (depth > kMaxNesting) fail(c, "nesting deeper than " + std::to_string(kMaxNesting) + " levels");
  skipWs(c);
  char ch = peek(c);
  switch (ch) {
  case '{': return parseObject(c, depth + 1);
  case '[': return parseArray(c, depth + 1);
  case '"': { Json v; v.type = JsonType::String; v.str = parseString(c); return v; }
  case 't': expect(c, 't'); expect(c, 'r'); expect(c, 'u'); expect(c, 'e');
    { Json v; v.type = JsonType::Bool; v.boolean = true; return v; }
  case 'f': expect(c, 'f'); expect(c, 'a'); expect(c, 'l'); expect(c, 's'); expect(c, 'e');
    { Json v; v.type = JsonType::Bool; v.boolean = false; return v; }
  case 'n': expect(c, 'n'); expect(c, 'u'); expect(c, 'l'); expect(c, 'l');
    return Json{};
  default: {
    Json v;
    v.type = JsonType::Number;
    v.number = parseNumber(c);
    return v;
  }
  }
}

} // namespace

const Json *Json::find(const std::string &key) const {
  for (const auto &kv : obj)
    if (kv.first == key) return &kv.second;
  return nullptr;
}

Json parseJson(const std::string &text) {
  Cursor c{text.data(), text.data() + text.size(), 1};
  Json v = parseValue(c, 0);
  skipWs(c);
  if (c.p != c.end) fail(c, std::string("trailing data after JSON value: '") + *c.p + "'");
  return v;
}

namespace {

void serializeValue(const Json &v, std::string &out) {
  switch (v.type) {
  case JsonType::Null: out += "null"; break;
  case JsonType::Bool: out += v.boolean ? "true" : "false"; break;
  case JsonType::Number: {
    if (!std::isfinite(v.number)) throw JsonError("cannot serialize non-finite number", 0);
    char buf[32];
    // Shortest form that round-trips to the same double.
    const auto res = std::to_chars(buf, buf + sizeof(buf), v.number);
    out.append(buf, res.ptr);
    break;
  }
  case JsonType::String:
    out += '"';
    for (unsigned char ch : v.str) {
      switch (ch) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (ch < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
          out += buf;
        } else out.push_back(static_cast<char>(ch));
      }
    }
    out += '"';
    break;
  case JsonType::Array:
    out += '[';
    for (size_t i = 0; i < v.arr.size(); ++i) {
      if (i) out += ',';
      serializeValue(v.arr[i], out);
    }
    out += ']';
    break;
  case JsonType::Object:
    out += '{';
    for (size_t i = 0; i < v.obj.size(); ++i) {
      if (i) out += ',';
      Json key;
      key.type = JsonType::String;
      key.str = v.obj[i].first;
      serializeValue(key, out);
      out += ':';
      serializeValue(v.obj[i].second, out);
    }
    out += '}';
    break;
  }
}

} // namespace

std::string serializeJson(const Json &v) {
  std::string out;
  out.reserve(256);
  serializeValue(v, out);
  return out;
}

} // namespace actinic
