// Minimal test helpers: TEST(name) registers a test, CHECK(expr) records a failure.
#pragma once

namespace t {
struct Register {
    Register(const char* name, void (*fn)());
};
void fail(const char* file, int line, const char* expr);
}  // namespace t

#define TEST(name)                                       \
    static void name();                                  \
    static const t::Register reg_##name(#name, name);    \
    static void name()

#define CHECK(expr)                                      \
    do {                                                 \
        if (!(expr)) t::fail(__FILE__, __LINE__, #expr); \
    } while (0)
