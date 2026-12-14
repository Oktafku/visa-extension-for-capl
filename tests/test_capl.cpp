#include <cstdint>
#include <cstring>
#include <stdexcept>

#include "capl/capl_table.h"
#include "core/engine.h"
#include "test.h"

using vx::capl::DllInfo4;

namespace {

const DllInfo4* rows() { return caplDllTable4; }

int functionCount() {
    int n = 0;
    while (rows()[1 + n].name[0] != '\0') ++n;
    return n;
}

}  // namespace

TEST(capl_table_version_row) {
    const DllInfo4& v = rows()[0];
    CHECK(std::strcmp(v.name, "CDLL_VERSION") == 0);
    CHECK(reinterpret_cast<uintptr_t>(v.address) == 2);
    CHECK(std::strcmp(v.category, "") == 0);
    CHECK(std::strcmp(v.hint, "") == 0);
    CHECK(v.resultType == 1);
    CHECK(v.parCount == 0xabcd);
    CHECK(std::strcmp(v.parTypes, "CDLL_EXP") == 0);
}

TEST(capl_table_lists_design_functions) {
    // Name and parameter type codes per row; 0xC6 is 'F' - 128, a double passed by reference.
    struct Row { const char* name; const char* types; };
    const Row expected[] = {
        {"visaOpen", "CC"},       {"visaState", "L"},          {"visaWrite", "LC"},
        {"visaQuery", "LC"},      {"visaRead", "L"},           {"visaResult", "LLCL"},
        {"visaWatch", "LCL"},     {"visaWatchRead", "LLCL"},   {"visaWatchAge", "LL"},
        {"visaLastError", "LCL"}, {"visaClose", "L"},          {"visaCloseAll", "L"},
        {"visaField", "CL\xC6"},  {"visaVersion", ""},
    };
    const int n = static_cast<int>(sizeof expected / sizeof expected[0]);
    CHECK(functionCount() == n);
    for (int i = 0; i < n && i < functionCount(); ++i) {
        const DllInfo4& r = rows()[1 + i];
        CHECK(std::strcmp(r.name, expected[i].name) == 0);
        CHECK(std::strcmp(r.parTypes, expected[i].types) == 0);
    }
}

TEST(capl_table_rows_are_consistent) {
    for (int i = 1; i <= functionCount(); ++i) {
        const DllInfo4& r = rows()[i];
        CHECK(std::strlen(r.name) < sizeof r.name);
        CHECK(r.address != nullptr);
        CHECK(std::strcmp(r.category, "VISA") == 0);
        CHECK(r.hint != nullptr && r.hint[0] != '\0');
        CHECK(r.resultType == 'L');
        CHECK(r.parCount == static_cast<int>(std::strlen(r.parTypes)));
        for (int k = 0; k < r.parCount; ++k) {
            CHECK(r.parNames[k] != nullptr && r.parNames[k][0] != '\0');
            // Every char parameter is an array (one dimension); nothing else is.
            CHECK(r.arrayDims[k] == (r.parTypes[k] == 'C' ? 1 : 0));
        }
    }
}

TEST(capl_table_ends_with_empty_row) {
    const DllInfo4& end = rows()[1 + functionCount()];
    CHECK(end.address == nullptr);
    CHECK(end.parCount == 0);
}

TEST(capl_field_parses_reply) {
    double v = 0;
    CHECK(visaField("25.4,85.0", 1, &v) == 1);
    CHECK(v == 85.0);
    CHECK(visaField("a,b", 0, &v) == 0);
}

TEST(capl_calls_reach_the_engine) {
    CHECK(visaVersion() == vx::capl::kDllVersion);
    CHECK(visaState(0) == vx::kErrBadHandle);
    CHECK(visaOpen("ASRL1::INSTR", "bogus=1") == vx::kErrBadArg);
    char text[64] = "";
    CHECK(visaLastError(0, text, static_cast<int32_t>(sizeof text)) == vx::kErrBadArg);
    CHECK(std::strstr(text, "unknown option") != nullptr);
}

TEST(capl_calls_do_not_let_exceptions_out) {
    CHECK(vx::capl::guarded([]() -> int32_t { throw std::runtime_error("boom"); }) == vx::kErrVisa);
    CHECK(vx::capl::guarded([]() -> int32_t { return 7; }) == 7);
}
