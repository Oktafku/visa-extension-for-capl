#include "test.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace t {
namespace {
struct Entry {
    const char* name;
    void (*fn)();
};
std::vector<Entry>& registry() {
    static std::vector<Entry> entries;
    return entries;
}
int failures = 0;
}  // namespace

Register::Register(const char* name, void (*fn)()) { registry().push_back({name, fn}); }

void fail(const char* file, int line, const char* expr) {
    std::printf("  FAIL %s:%d: %s\n", file, line, expr);
    ++failures;
}
}  // namespace t

// Usage: vxtests [name-filter]
int main(int argc, char** argv) {
    int run = 0;
    int failed = 0;
    for (const auto& e : t::registry()) {
        if (argc > 1 && std::strstr(e.name, argv[1]) == nullptr) continue;
        const int before = t::failures;
        e.fn();
        ++run;
        if (t::failures != before) {
            ++failed;
            std::printf("FAILED %s\n", e.name);
        } else {
            std::printf("ok     %s\n", e.name);
        }
    }
    std::printf("%d tests, %d failed\n", run, failed);
    return (failed == 0 && run > 0) ? 0 : 1;
}
