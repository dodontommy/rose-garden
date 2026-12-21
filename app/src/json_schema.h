// A JSON Schema (draft-07) check, for the launcher's manifest against RecompLauncher's schema (the self-test's
// manifest-valid step). It knows every validation keyword of draft-07 but `format` and `contentMediaType` (which
// draft-07 makes annotations) and remote $refs; a schema using a keyword it does not know is a problem in itself,
// so a schema it cannot fully apply never passes.
#pragma once
#include <string>
#include <vector>

#include "json.h"

namespace rg::json {

// Every way `doc` breaks `schema`, as "<JSON pointer>: <what>"; empty when it holds.
std::vector<std::string> validate(const Value &schema, const Value &doc);

}  // namespace rg::json
