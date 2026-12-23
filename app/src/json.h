// A small JSON reader (RFC 8259) for what the program reads as JSON: the launcher's manifest and its schema (the
// self-test's manifest-valid step) and the self-test's own reports.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rg::json {

struct Value {
  enum class Type { kNull, kBool, kNumber, kString, kArray, kObject };
  Type type = Type::kNull;
  bool boolean = false;
  double number = 0;
  std::string string;
  std::vector<Value> array;
  std::vector<std::pair<std::string, Value>> object;  // in the order written

  // Defined in json.cpp, where Value is complete: Clang would otherwise define them while std::pair<std::string, Value>
  // is still being declared (its conditionally explicit default constructor asks whether Value has one).
  Value();
  Value(const Value &);
  Value(Value &&) noexcept;
  Value &operator=(const Value &);
  Value &operator=(Value &&) noexcept;
  ~Value();

  bool is(Type t) const { return type == t; }
  // The member `key` of an object, or null (also when this is not an object).
  const Value *get(std::string_view key) const;
  // The member's string, or `fallback` when it is absent or not a string.
  std::string str(std::string_view key, const std::string &fallback = {}) const;
};

// Reads `text` whole. On failure: null, and `error` says where ("line 3, column 7: ...").
std::optional<Value> parse(std::string_view text, std::string &error);

// JSON equality: numbers by value, objects whatever their members' order.
bool equal(const Value &a, const Value &b);

// The value written out compactly, cut to about `max` characters (for messages).
std::string brief(const Value &v, size_t max = 60);

const char *type_name(Value::Type t);

}  // namespace rg::json
