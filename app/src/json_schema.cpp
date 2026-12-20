#include "json_schema.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <regex>
#include <set>

#include "utf8.h"

namespace rg::json {
namespace {

// Keywords that say something about the schema but check nothing (draft-07, and editors' common additions).
const std::set<std::string, std::less<>> kAnnotations = {
    "$schema", "$id", "$comment", "title", "description", "default", "examples", "definitions", "deprecated",
    "deprecationMessage", "markdownDescription", "readOnly", "writeOnly", "format", "contentMediaType",
    "contentEncoding", "enumDescriptions", "markdownEnumDescriptions"};

// The validation keywords this check applies.
const std::set<std::string, std::less<>> kKeywords = {
    "$ref", "type", "enum", "const", "properties", "required", "additionalProperties", "patternProperties",
    "propertyNames", "minProperties", "maxProperties", "dependencies", "items", "additionalItems", "minItems",
    "maxItems", "uniqueItems", "contains", "minLength", "maxLength", "pattern", "minimum", "maximum",
    "exclusiveMinimum", "exclusiveMaximum", "multipleOf", "allOf", "anyOf", "oneOf", "not", "if", "then", "else"};

std::string escape_pointer(const std::string &s) {
  std::string out;
  for (const char c : s) {
    if (c == '~') out += "~0";
    else if (c == '/') out += "~1";
    else out += c;
  }
  return out;
}

size_t code_points(const std::string &s) {
  size_t n = 0;
  for (size_t i = 0; i < s.size(); ++n) next_code_point(s, i);
  return n;
}

std::string num(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%g", v);
  return b;
}

class Checker {
 public:
  explicit Checker(const Value &root) : root_(root) {}

  void check(const Value &s, const Value &d, const std::string &at, std::vector<std::string> &out, int depth) {
    const std::string where = at.empty() ? "(the whole file)" : at;
    if (depth > 64) {
      out.push_back(where + ": the schema refers to itself too deeply to follow");
      return;
    }
    if (s.is(Value::Type::kBool)) {
      if (!s.boolean) out.push_back(where + ": nothing is allowed here");
      return;
    }
    if (!s.is(Value::Type::kObject)) {
      out.push_back(where + ": its schema is not an object");
      return;
    }
    for (const auto &[k, v] : s.object)
      if (!kKeywords.count(k) && !kAnnotations.count(k))
        out.push_back(where + ": the schema's keyword \"" + k + "\" is not one this check applies");

    if (const Value *ref = s.get("$ref")) {
      const Value *target = ref->is(Value::Type::kString) ? resolve(ref->string) : nullptr;
      if (!target) {
        out.push_back(where + ": the schema's $ref " + brief(*ref) + " leads nowhere");
        return;
      }
      check(*target, d, at, out, depth + 1);  // draft-07: a $ref's siblings are not applied
      return;
    }

    if (const Value *t = s.get("type")) {
      bool ok = false;
      std::string wanted;
      auto one = [&](const Value &name) {
        if (!name.is(Value::Type::kString)) return;
        wanted += (wanted.empty() ? "" : " or ") + name.string;
        ok = ok || type_is(d, name.string);
      };
      if (t->is(Value::Type::kArray)) {
        for (const Value &n : t->array) one(n);
      } else {
        one(*t);
      }
      if (!ok) {
        out.push_back(where + ": is " + std::string(type_name(d.type)) + " " + brief(d, 30) + ", not " + wanted);
        return;  // the rest would only repeat it
      }
    }
    if (const Value *e = s.get("enum"); e && e->is(Value::Type::kArray)) {
      if (std::none_of(e->array.begin(), e->array.end(), [&](const Value &x) { return equal(x, d); }))
        out.push_back(where + ": " + brief(d, 40) + " is not one of " + brief(*e, 120));
    }
    if (const Value *c = s.get("const"); c && !equal(*c, d))
      out.push_back(where + ": is " + brief(d, 40) + ", not " + brief(*c, 40));

    if (d.is(Value::Type::kNumber)) numbers(s, d, where, out);
    if (d.is(Value::Type::kString)) strings(s, d, where, out);
    if (d.is(Value::Type::kArray)) arrays(s, d, at, out, depth);
    if (d.is(Value::Type::kObject)) objects(s, d, at, out, depth);

    if (const Value *all = s.get("allOf"); all && all->is(Value::Type::kArray))
      for (const Value &sub : all->array) check(sub, d, at, out, depth + 1);
    if (const Value *any = s.get("anyOf"); any && any->is(Value::Type::kArray)) {
      std::vector<std::string> first;
      bool ok = false;
      for (size_t i = 0; i < any->array.size() && !ok; ++i) {
        std::vector<std::string> tried;
        check(any->array[i], d, at, tried, depth + 1);
        ok = tried.empty();
        if (i == 0) first = tried;
      }
      if (!ok)
        out.push_back(where + ": matches none of anyOf's " + std::to_string(any->array.size()) +
                      " schemas (the first: " + (first.empty() ? std::string("?") : first[0]) + ")");
    }
    if (const Value *one = s.get("oneOf"); one && one->is(Value::Type::kArray)) {
      int passed = 0;
      for (const Value &sub : one->array) {
        std::vector<std::string> tried;
        check(sub, d, at, tried, depth + 1);
        passed += tried.empty();
      }
      if (passed != 1)
        out.push_back(where + ": matches " + std::to_string(passed) + " of oneOf's schemas, not exactly one");
    }
    if (const Value *n = s.get("not")) {
      std::vector<std::string> tried;
      check(*n, d, at, tried, depth + 1);
      if (tried.empty()) out.push_back(where + ": matches the schema it must not (" + brief(*n, 80) + ")");
    }
    if (const Value *cond = s.get("if")) {
      std::vector<std::string> tried;
      check(*cond, d, at, tried, depth + 1);
      if (const Value *branch = s.get(tried.empty() ? "then" : "else")) check(*branch, d, at, out, depth + 1);
    }
  }

 private:
  static bool type_is(const Value &d, const std::string &name) {
    if (name == "integer") return d.is(Value::Type::kNumber) && std::floor(d.number) == d.number;
    if (name == "number") return d.is(Value::Type::kNumber);
    if (name == "string") return d.is(Value::Type::kString);
    if (name == "boolean") return d.is(Value::Type::kBool);
    if (name == "object") return d.is(Value::Type::kObject);
    if (name == "array") return d.is(Value::Type::kArray);
    if (name == "null") return d.is(Value::Type::kNull);
    return false;
  }

  const Value *resolve(const std::string &ref) {
    if (ref.empty() || ref[0] != '#') return nullptr;  // only references inside the schema itself
    const Value *v = &root_;
    size_t i = 1;
    while (v && i < ref.size()) {
      if (ref[i] != '/') return nullptr;
      const size_t next = ref.find('/', i + 1);
      std::string part = ref.substr(i + 1, next == std::string::npos ? std::string::npos : next - i - 1);
      std::string key;
      for (size_t k = 0; k < part.size(); ++k) {
        if (part[k] == '~' && k + 1 < part.size()) {
          key += part[k + 1] == '1' ? '/' : '~';
          ++k;
        } else {
          key += part[k];
        }
      }
      if (v->is(Value::Type::kArray)) {
        char *end = nullptr;
        const unsigned long idx = std::strtoul(key.c_str(), &end, 10);
        v = end && *end == 0 && idx < v->array.size() ? &v->array[idx] : nullptr;
      } else {
        v = v->get(key);
      }
      i = next == std::string::npos ? ref.size() : next;
    }
    return v;
  }

  // Whether `pattern` (ECMA-262, as JSON Schema's) finds a match anywhere in `s`.
  bool search(const std::string &pattern, const std::string &s, const std::string &where, std::vector<std::string> &out) {
    auto it = regex_.find(pattern);
    if (it == regex_.end()) {
      try {
        it = regex_.emplace(pattern, std::regex(pattern, std::regex::ECMAScript)).first;
      } catch (const std::regex_error &) {
        out.push_back(where + ": the schema's pattern " + pattern + " cannot be read");
        return true;
      }
    }
    return std::regex_search(s, it->second);
  }

  void numbers(const Value &s, const Value &d, const std::string &where, std::vector<std::string> &out) {
    const double x = d.number;
    auto bound = [&](const char *k, auto bad, const char *says) {
      if (const Value *b = s.get(k); b && b->is(Value::Type::kNumber) && bad(x, b->number))
        out.push_back(where + ": " + num(x) + " " + says + " " + num(b->number));
    };
    bound("minimum", [](double a, double b) { return a < b; }, "is below the minimum");
    bound("maximum", [](double a, double b) { return a > b; }, "is above the maximum");
    bound("exclusiveMinimum", [](double a, double b) { return a <= b; }, "is not above");
    bound("exclusiveMaximum", [](double a, double b) { return a >= b; }, "is not below");
    if (const Value *m = s.get("multipleOf"); m && m->is(Value::Type::kNumber) && m->number > 0) {
      const double q = x / m->number;
      if (std::abs(q - std::round(q)) > 1e-9) out.push_back(where + ": " + num(x) + " is not a multiple of " + num(m->number));
    }
  }

  void strings(const Value &s, const Value &d, const std::string &where, std::vector<std::string> &out) {
    const size_t n = code_points(d.string);
    if (const Value *m = s.get("minLength"); m && m->is(Value::Type::kNumber) && static_cast<double>(n) < m->number)
      out.push_back(where + ": \"" + d.string + "\" is shorter than " + num(m->number) + " characters");
    if (const Value *m = s.get("maxLength"); m && m->is(Value::Type::kNumber) && static_cast<double>(n) > m->number)
      out.push_back(where + ": " + brief(d, 40) + " is longer than " + num(m->number) + " characters");
    if (const Value *p = s.get("pattern"); p && p->is(Value::Type::kString) && !search(p->string, d.string, where, out))
      out.push_back(where + ": \"" + d.string + "\" does not match " + p->string);
  }

  void arrays(const Value &s, const Value &d, const std::string &at, std::vector<std::string> &out, int depth) {
    const std::string where = at.empty() ? "(the whole file)" : at;
    const double n = static_cast<double>(d.array.size());
    if (const Value *m = s.get("minItems"); m && m->is(Value::Type::kNumber) && n < m->number)
      out.push_back(where + ": has " + num(n) + " items, fewer than " + num(m->number));
    if (const Value *m = s.get("maxItems"); m && m->is(Value::Type::kNumber) && n > m->number)
      out.push_back(where + ": has " + num(n) + " items, more than " + num(m->number));
    if (const Value *u = s.get("uniqueItems"); u && u->is(Value::Type::kBool) && u->boolean) {
      for (size_t i = 0; i < d.array.size(); ++i)
        for (size_t j = i + 1; j < d.array.size(); ++j)
          if (equal(d.array[i], d.array[j]))
            out.push_back(where + ": items " + std::to_string(i) + " and " + std::to_string(j) + " are the same");
    }
    if (const Value *items = s.get("items")) {
      if (items->is(Value::Type::kArray)) {
        for (size_t i = 0; i < d.array.size(); ++i) {
          const std::string p = at + "/" + std::to_string(i);
          if (i < items->array.size()) check(items->array[i], d.array[i], p, out, depth + 1);
          else if (const Value *more = s.get("additionalItems")) check(*more, d.array[i], p, out, depth + 1);
        }
      } else {
        for (size_t i = 0; i < d.array.size(); ++i)
          check(*items, d.array[i], at + "/" + std::to_string(i), out, depth + 1);
      }
    }
    if (const Value *c = s.get("contains")) {
      bool found = false;
      for (size_t i = 0; i < d.array.size() && !found; ++i) {
        std::vector<std::string> tried;
        check(*c, d.array[i], at + "/" + std::to_string(i), tried, depth + 1);
        found = tried.empty();
      }
      if (!found) out.push_back(where + ": no item matches what it must contain (" + brief(*c, 80) + ")");
    }
  }

  void objects(const Value &s, const Value &d, const std::string &at, std::vector<std::string> &out, int depth) {
    const std::string where = at.empty() ? "(the whole file)" : at;
    if (const Value *req = s.get("required"); req && req->is(Value::Type::kArray))
      for (const Value &k : req->array)
        if (k.is(Value::Type::kString) && !d.get(k.string))
          out.push_back(where + ": \"" + k.string + "\" is required and missing");
    const double n = static_cast<double>(d.object.size());
    if (const Value *m = s.get("minProperties"); m && m->is(Value::Type::kNumber) && n < m->number)
      out.push_back(where + ": has fewer than " + num(m->number) + " members");
    if (const Value *m = s.get("maxProperties"); m && m->is(Value::Type::kNumber) && n > m->number)
      out.push_back(where + ": has more than " + num(m->number) + " members");
    const Value *props = s.get("properties");
    const Value *patterns = s.get("patternProperties");
    const Value *extra = s.get("additionalProperties");
    const Value *names = s.get("propertyNames");
    const Value *deps = s.get("dependencies");
    for (const auto &[k, v] : d.object) {
      const std::string p = at + "/" + escape_pointer(k);
      bool covered = false;
      if (props) {
        if (const Value *ps = props->get(k)) {
          covered = true;
          check(*ps, v, p, out, depth + 1);
        }
      }
      if (patterns && patterns->is(Value::Type::kObject)) {
        for (const auto &[pat, ps] : patterns->object) {
          if (search(pat, k, where, out)) {
            covered = true;
            check(ps, v, p, out, depth + 1);
          }
        }
      }
      if (!covered && extra) {
        if (extra->is(Value::Type::kBool) && !extra->boolean)
          out.push_back(where + ": \"" + k + "\" is not a member this place allows");
        else
          check(*extra, v, p, out, depth + 1);
      }
      if (names) {
        Value name;
        name.type = Value::Type::kString;
        name.string = k;
        std::vector<std::string> tried;
        check(*names, name, p, tried, depth + 1);
        for (const std::string &t : tried) out.push_back(where + ": the member's name \"" + k + "\": " + t);
      }
      if (deps && deps->is(Value::Type::kObject)) {
        if (const Value *dep = deps->get(k)) {
          if (dep->is(Value::Type::kArray)) {
            for (const Value &other : dep->array)
              if (other.is(Value::Type::kString) && !d.get(other.string))
                out.push_back(where + ": \"" + k + "\" needs \"" + other.string + "\" beside it");
          } else {
            check(*dep, d, at, out, depth + 1);
          }
        }
      }
    }
  }

  const Value &root_;
  std::map<std::string, std::regex> regex_;
};

}  // namespace

std::vector<std::string> validate(const Value &schema, const Value &doc) {
  Checker c(schema);
  std::vector<std::string> out;
  c.check(schema, doc, "", out, 0);
  // The same problem met along two paths (anyOf, allOf) is said once.
  std::vector<std::string> unique;
  for (const std::string &p : out)
    if (std::find(unique.begin(), unique.end(), p) == unique.end()) unique.push_back(p);
  return unique;
}

}  // namespace rg::json
