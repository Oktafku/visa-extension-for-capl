#include <cstring>

#include "core/visa_api.h"
#include "test.h"

#if !defined(_WIN32)
// The Linux CI image has no VISA installed: the loader must say so instead of crashing.
TEST(loader_missing_library_is_null) {
    char err[256] = "";
    CHECK(vx::loadSystemVisa(err, sizeof err) == nullptr);
    CHECK(std::strlen(err) > 0);
    // A second call returns the same cached answer.
    char err2[256] = "";
    CHECK(vx::loadSystemVisa(err2, sizeof err2) == nullptr);
    CHECK(std::strcmp(err, err2) == 0);
}
#endif
