// Number extraction from instrument replies such as "25.4,85.0" or "OK 12 -3.5".
#pragma once

namespace vx {

// Splits `text` at commas, semicolons, spaces, tabs, CR and LF (a run of separators counts as one)
// and parses field `index` (0-based) as a number. The decimal point is always '.', whatever the
// process locale. Returns false if the field is missing or not entirely a number.
bool parseField(const char* text, int index, double* value);

}  // namespace vx
