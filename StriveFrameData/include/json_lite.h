#pragma once

// Minimal JSON reader for situation files (no dependencies). Numbers are kept as int64 (the format has no fractions)
// and as double. Parse errors give a message with the byte offset.

#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace jsonlite {

struct Value {
  enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
  bool b = false;
  double num = 0;
  int64_t integer = 0;
  std::string str;
  std::vector<Value> arr;
  std::map<std::string, Value> obj;

  bool isObject() const { return type == Type::Object; }
  bool isArray() const { return type == Type::Array; }
  bool isString() const { return type == Type::String; }
  bool isNumber() const { return type == Type::Number; }

  // object member or a shared null
  const Value &operator[](const std::string &key) const {
    static const Value null_value;
    if (type != Type::Object) return null_value;
    auto it = obj.find(key);
    return it == obj.end() ? null_value : it->second;
  }
  const Value &at(size_t i) const {
    static const Value null_value;
    return (type == Type::Array && i < arr.size()) ? arr[i] : null_value;
  }
  size_t size() const { return type == Type::Array ? arr.size() : type == Type::Object ? obj.size() : 0; }

  int64_t asInt(int64_t fallback = 0) const { return type == Type::Number ? integer : (type == Type::Bool ? (b ? 1 : 0) : fallback); }
  bool asBool(bool fallback = false) const { return type == Type::Bool ? b : (type == Type::Number ? integer != 0 : fallback); }
  std::string asString(const std::string &fallback = "") const { return type == Type::String ? str : fallback; }
};

class Parser {
public:
  explicit Parser(const std::string &text) : s(text) {}

  bool parse(Value &out, std::string &error) {
    try {
      skip();
      out = value();
      skip();
      if (pos != s.size()) fail("trailing characters");
      return true;
    } catch (const std::string &e) {
      error = e;
      return false;
    }
  }

private:
  const std::string &s;
  size_t pos = 0;

  [[noreturn]] void fail(const char *what) { throw std::string(what) + " at byte " + std::to_string(pos); }

  void skip() {
    while (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\n' || s[pos] == '\r')) ++pos;
  }

  char peek() {
    if (pos >= s.size()) fail("unexpected end");
    return s[pos];
  }

  void expect(const char *word) {
    for (const char *c = word; *c; ++c) {
      if (pos >= s.size() || s[pos] != *c) fail("unexpected token");
      ++pos;
    }
  }

  Value value() {
    Value v;
    const char c = peek();
    if (c == '{') {
      v.type = Value::Type::Object;
      ++pos;
      skip();
      if (peek() == '}') {
        ++pos;
        return v;
      }
      while (true) {
        skip();
        if (peek() != '"') fail("expected a key");
        std::string key = string();
        skip();
        if (peek() != ':') fail("expected ':'");
        ++pos;
        skip();
        v.obj[key] = value();
        skip();
        if (peek() == ',') {
          ++pos;
          continue;
        }
        if (peek() == '}') {
          ++pos;
          return v;
        }
        fail("expected ',' or '}'");
      }
    }
    if (c == '[') {
      v.type = Value::Type::Array;
      ++pos;
      skip();
      if (peek() == ']') {
        ++pos;
        return v;
      }
      while (true) {
        skip();
        v.arr.push_back(value());
        skip();
        if (peek() == ',') {
          ++pos;
          continue;
        }
        if (peek() == ']') {
          ++pos;
          return v;
        }
        fail("expected ',' or ']'");
      }
    }
    if (c == '"') {
      v.type = Value::Type::String;
      v.str = string();
      return v;
    }
    if (c == 't') {
      expect("true");
      v.type = Value::Type::Bool;
      v.b = true;
      return v;
    }
    if (c == 'f') {
      expect("false");
      v.type = Value::Type::Bool;
      return v;
    }
    if (c == 'n') {
      expect("null");
      return v;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
      const size_t start = pos;
      if (s[pos] == '-') ++pos;
      bool fraction = false;
      while (pos < s.size() && ((s[pos] >= '0' && s[pos] <= '9') || s[pos] == '.' || s[pos] == 'e' || s[pos] == 'E' || s[pos] == '+' || s[pos] == '-')) {
        if (s[pos] == '.' || s[pos] == 'e' || s[pos] == 'E') fraction = true;
        ++pos;
      }
      const std::string text = s.substr(start, pos - start);
      v.type = Value::Type::Number;
      try {
        v.num = std::stod(text);
        v.integer = fraction ? static_cast<int64_t>(v.num) : std::stoll(text);
      } catch (...) {
        fail("bad number");
      }
      return v;
    }
    fail("unexpected character");
  }

  std::string string() {
    ++pos; // opening quote
    std::string out;
    while (true) {
      if (pos >= s.size()) fail("unterminated string");
      const char c = s[pos++];
      if (c == '"') return out;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos >= s.size()) fail("unterminated escape");
      const char e = s[pos++];
      switch (e) {
      case '"': out += '"'; break;
      case '\\': out += '\\'; break;
      case '/': out += '/'; break;
      case 'b': out += '\b'; break;
      case 'f': out += '\f'; break;
      case 'n': out += '\n'; break;
      case 'r': out += '\r'; break;
      case 't': out += '\t'; break;
      case 'u': {
        if (pos + 4 > s.size()) fail("bad \\u escape");
        const unsigned cp = static_cast<unsigned>(std::stoul(s.substr(pos, 4), nullptr, 16));
        pos += 4;
        // UTF-8 encode (no surrogate pairs: names are typed by hand)
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) {
          out += static_cast<char>(0xC0 | (cp >> 6));
          out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
          out += static_cast<char>(0xE0 | (cp >> 12));
          out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
          out += static_cast<char>(0x80 | (cp & 0x3F));
        }
        break;
      }
      default: fail("bad escape");
      }
    }
  }
};

// quote and escape a string for writing
inline std::string quote(const std::string &in) {
  std::string out = "\"";
  for (unsigned char c : in) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
    } else out += static_cast<char>(c);
  }
  return out + "\"";
}

// write a value back as compact JSON (object keys come out sorted: Value keeps them in a map)
inline std::string dump(const Value &v) {
  switch (v.type) {
  case Value::Type::Null: return "null";
  case Value::Type::Bool: return v.b ? "true" : "false";
  case Value::Type::Number: {
    if (static_cast<double>(v.integer) == v.num) return std::to_string(v.integer);
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", v.num);
    return buf;
  }
  case Value::Type::String: return quote(v.str);
  case Value::Type::Array: {
    std::string out = "[";
    for (size_t i = 0; i < v.arr.size(); ++i) out += (i ? ", " : "") + dump(v.arr[i]);
    return out + "]";
  }
  case Value::Type::Object: {
    std::string out = "{";
    bool first = true;
    for (const auto &[k, x] : v.obj) {
      out += (first ? "" : ", ") + quote(k) + ": " + dump(x);
      first = false;
    }
    return out + "}";
  }
  }
  return "null";
}

inline Value string(const std::string &s) {
  Value v;
  v.type = Value::Type::String;
  v.str = s;
  return v;
}

} // namespace jsonlite
