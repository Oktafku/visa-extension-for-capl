#include "core/fields.h"

#include <charconv>
#include <cstring>

namespace vx {
namespace {
bool isSeparator(char c) {
    return c == ',' || c == ';' || c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
}  // namespace

bool parseField(const char* text, int index, double* value) {
    if (text == nullptr || value == nullptr || index < 0) return false;
    const char* p = text;
    for (int field = 0;; ++field) {
        while (*p != '\0' && isSeparator(*p)) ++p;
        if (*p == '\0') return false;
        const char* start = p;
        while (*p != '\0' && !isSeparator(*p)) ++p;
        if (field != index) continue;

        // std::from_chars ignores the locale but does not accept a leading '+'.
        if (*start == '+') ++start;
        double v = 0;
        const auto r = std::from_chars(start, p, v);
        if (r.ec != std::errc() || r.ptr != p) return false;
        *value = v;
        return true;
    }
}

}  // namespace vx
