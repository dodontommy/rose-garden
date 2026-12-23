#include "json.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rg::json {
namespace {

class Reader {
 public:
  explicit Reader(std::string_view t) : t_(t) {}

  bool document(Value &out) {
    space();
    if (!value(out, 0)) return false;
    space();
    if (i_ != t_.size()) return fail("text after the value");
    return true;
  }

  std::string error() const {
    size_t line = 1, col = 1;
    for (size_t k = 0; k < at_ && k < t_.size(); ++k) {
      if (t_[k] == '\n') {
        ++line;
        col = 1;
      } else {
        ++col;
      }
    }
    return "line " + std::to_string(line) + ", column " + std::to_string(col) + ": " + why_;
  }

 private:
  bool fail(const std::string &why) {
    if (why_.empty()) {
      why_ = why;
      at_ = i_;
    }
    return false;
  }
  void space() {
    while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\n' || t_[i_] == '\r')) ++i_;
  }
  bool word(std::string_view w) {
    if (t_.substr(i_, w.size()) != w) return fail("expected " + std::string(w));
    i_ += w.size();
    return true;
  }

  bool value(Value &v, int depth) {
    if (depth > 200) return fail("nested too deeply");
    if (i_ >= t_.size()) return fail("expected a value, found the end");
    const char c = t_[i_];
    if (c == '{') return object(v, depth);
    if (c == '[') return array(v, depth);
    if (c == '"') {
      v.type = Value::Type::kString;
      return string(v.string);
    }
    if (c == 't') {
      v.type = Value::Type::kBool;
      v.boolean = true;
      return word("true");
    }
    if (c == 'f') {
      v.type = Value::Type::kBool;
      return word("false");
    }
    if (c == 'n') {
      v.type = Value::Type::kNull;
      return word("null");
    }
    if (c == '-' || (c >= '0' && c <= '9')) return number(v);
    return fail(std::string("unexpected character '") + c + "'");
  }

  bool object(Value &v, int depth) {
    v.type = Value::Type::kObject;
    ++i_;
    space();
    if (i_ < t_.size() && t_[i_] == '}') {
      ++i_;
      return true;
    }
    for (;;) {
      space();
      if (i_ >= t_.size() || t_[i_] != '"') return fail("expected a member's name in quotes");
      std::string key;
      if (!string(key)) return false;
      for (const auto &m : v.object)
        if (m.first == key) return fail("the member \"" + key + "\" is given twice");
      space();
      if (i_ >= t_.size() || t_[i_] != ':') return fail("expected ':'");
      ++i_;
      space();
      Value member;
      if (!value(member, depth + 1)) return false;
      v.object.emplace_back(std::move(key), std::move(member));
      space();
      if (i_ < t_.size() && t_[i_] == ',') {
        ++i_;
        continue;
      }
      if (i_ < t_.size() && t_[i_] == '}') {
        ++i_;
        return true;
      }
      return fail("expected ',' or '}'");
    }
  }

  bool array(Value &v, int depth) {
    v.type = Value::Type::kArray;
    ++i_;
    space();
    if (i_ < t_.size() && t_[i_] == ']') {
      ++i_;
      return true;
    }
    for (;;) {
      space();
      Value item;
      if (!value(item, depth + 1)) return false;
      v.array.push_back(std::move(item));
      space();
      if (i_ < t_.size() && t_[i_] == ',') {
        ++i_;
        continue;
      }
      if (i_ < t_.size() && t_[i_] == ']') {
        ++i_;
        return true;
      }
      return fail("expected ',' or ']'");
    }
  }

  bool hex4(uint32_t &out) {
    if (i_ + 4 > t_.size()) return fail("a \\u escape needs four hex digits");
    out = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = t_[i_++];
      out <<= 4;
      if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
      else return fail("a \\u escape needs four hex digits");
    }
    return true;
  }

  bool string(std::string &out) {
    ++i_;  // the opening quote
    for (;;) {
      if (i_ >= t_.size()) return fail("a string is not closed");
      const unsigned char c = static_cast<unsigned char>(t_[i_]);
      if (c == '"') {
        ++i_;
        return true;
      }
      if (c < 0x20) return fail("a control character inside a string");
      if (c != '\\') {
        out += static_cast<char>(c);
        ++i_;
        continue;
      }
      if (++i_ >= t_.size()) return fail("a string is not closed");
      const char e = t_[i_++];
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
          uint32_t cp = 0;
          if (!hex4(cp)) return false;
          if (cp >= 0xD800 && cp <= 0xDBFF) {
            uint32_t lo = 0;
            if (t_.substr(i_, 2) != "\\u") return fail("a lone high surrogate");
            i_ += 2;
            if (!hex4(lo)) return false;
            if (lo < 0xDC00 || lo > 0xDFFF) return fail("a high surrogate without its low one");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
          } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            return fail("a lone low surrogate");
          }
          append_utf8(out, static_cast<char32_t>(cp));
          break;
        }
        default: return fail(std::string("unknown escape \\") + e);
      }
    }
  }

  static void append_utf8(std::string &out, char32_t cp) {
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  bool number(Value &v) {
    const size_t start = i_;
    if (t_[i_] == '-') ++i_;
    auto digits = [&] {
      const size_t from = i_;
      while (i_ < t_.size() && t_[i_] >= '0' && t_[i_] <= '9') ++i_;
      return i_ > from;
    };
    if (i_ < t_.size() && t_[i_] == '0') {
      ++i_;
    } else if (!digits()) {
      return fail("a number needs digits");
    }
    if (i_ < t_.size() && t_[i_] == '.') {
      ++i_;
      if (!digits()) return fail("a number needs digits after its point");
    }
    if (i_ < t_.size() && (t_[i_] == 'e' || t_[i_] == 'E')) {
      ++i_;
      if (i_ < t_.size() && (t_[i_] == '+' || t_[i_] == '-')) ++i_;
      if (!digits()) return fail("a number needs digits in its exponent");
    }
    v.type = Value::Type::kNumber;
    v.number = std::strtod(std::string(t_.substr(start, i_ - start)).c_str(), nullptr);
    return true;
  }

  std::string_view t_;
  size_t i_ = 0, at_ = 0;
  std::string why_;
};

void write(const Value &v, std::string &out, size_t max) {
  if (out.size() > max) return;
  switch (v.type) {
    case Value::Type::kNull: out += "null"; break;
    case Value::Type::kBool: out += v.boolean ? "true" : "false"; break;
    case Value::Type::kNumber: {
      char b[40];
      std::snprintf(b, sizeof b, "%.17g", v.number);
      out += b;
      break;
    }
    case Value::Type::kString: out += "\"" + v.string + "\""; break;
    case Value::Type::kArray:
      out += '[';
      for (size_t i = 0; i < v.array.size() && out.size() <= max; ++i) {
        if (i) out += ", ";
        write(v.array[i], out, max);
      }
      out += ']';
      break;
    case Value::Type::kObject:
      out += '{';
      for (size_t i = 0; i < v.object.size() && out.size() <= max; ++i) {
        if (i) out += ", ";
        out += "\"" + v.object[i].first + "\": ";
        write(v.object[i].second, out, max);
      }
      out += '}';
      break;
  }
}

}  // namespace

Value::Value() = default;
Value::Value(const Value &) = default;
Value::Value(Value &&) noexcept = default;
Value &Value::operator=(const Value &) = default;
Value &Value::operator=(Value &&) noexcept = default;
Value::~Value() = default;

const Value *Value::get(std::string_view key) const {
  if (type != Type::kObject) return nullptr;
  for (const auto &m : object)
    if (m.first == key) return &m.second;
  return nullptr;
}

std::string Value::str(std::string_view key, const std::string &fallback) const {
  const Value *v = get(key);
  return v && v->type == Type::kString ? v->string : fallback;
}

std::optional<Value> parse(std::string_view text, std::string &error) {
  if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);  // a byte-order mark
  Reader r(text);
  Value v;
  if (!r.document(v)) {
    error = r.error();
    return std::nullopt;
  }
  return v;
}

bool equal(const Value &a, const Value &b) {
  if (a.type != b.type) return false;
  switch (a.type) {
    case Value::Type::kNull: return true;
    case Value::Type::kBool: return a.boolean == b.boolean;
    case Value::Type::kNumber: return a.number == b.number;
    case Value::Type::kString: return a.string == b.string;
    case Value::Type::kArray:
      if (a.array.size() != b.array.size()) return false;
      for (size_t i = 0; i < a.array.size(); ++i)
        if (!equal(a.array[i], b.array[i])) return false;
      return true;
    case Value::Type::kObject:
      if (a.object.size() != b.object.size()) return false;
      for (const auto &m : a.object) {
        const Value *o = b.get(m.first);
        if (!o || !equal(m.second, *o)) return false;
      }
      return true;
  }
  return false;
}

std::string brief(const Value &v, size_t max) {
  std::string out;
  write(v, out, max);
  if (out.size() > max) {
    size_t cut = max;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;  // not inside a character
    out = out.substr(0, cut) + "…";
  }
  return out;
}

const char *type_name(Value::Type t) {
  switch (t) {
    case Value::Type::kNull: return "null";
    case Value::Type::kBool: return "boolean";
    case Value::Type::kNumber: return "number";
    case Value::Type::kString: return "string";
    case Value::Type::kArray: return "array";
    case Value::Type::kObject: return "object";
  }
  return "?";
}

}  // namespace rg::json
