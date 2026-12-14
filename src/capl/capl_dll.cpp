// CAPL entry points for CANoe and CANalyzer. Each call only queues work for a session's worker thread
// or copies a finished result, so the measurement never waits on instrument I/O.
#include "capl/capl_table.h"

#include <mutex>

#include "core/engine.h"
#include "core/fields.h"

#if defined(_WIN32)
#include <windows.h>
#endif

using vx::capl::DllInfo4;
using vx::capl::Function;

namespace {

// Keeps the DLL loaded until the process ends, so a worker thread never runs inside an unloaded DLL.
void pinModule() {
#if defined(_WIN32)
    static std::once_flag once;
    std::call_once(once, [] {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&pinModule), &self);
    });
#endif
}

template <typename F>
Function fn(F f) {
    return reinterpret_cast<Function>(f);
}

constexpr char kRefDouble = static_cast<char>('F' - 128);  // "float&" in CAPL

}  // namespace

static_assert(vx::capl::kErrInternal == vx::kErrVisa, "internal errors are reported as VISA errors");

using vx::capl::guarded;

VX_EXPORT int32_t VX_CALL visaOpen(const char* resource, const char* options) {
    return guarded([&] {
        pinModule();
        return vx::defaultEngine().open(resource, options);
    });
}
VX_EXPORT int32_t VX_CALL visaState(int32_t h) {
    return guarded([&] { return vx::defaultEngine().state(h); });
}
VX_EXPORT int32_t VX_CALL visaWrite(int32_t h, const char* command) {
    return guarded([&] { return vx::defaultEngine().write(h, command); });
}
VX_EXPORT int32_t VX_CALL visaQuery(int32_t h, const char* command) {
    return guarded([&] { return vx::defaultEngine().query(h, command); });
}
VX_EXPORT int32_t VX_CALL visaRead(int32_t h) {
    return guarded([&] { return vx::defaultEngine().read(h); });
}
VX_EXPORT int32_t VX_CALL visaResult(int32_t h, int32_t job, char* reply, int32_t size) {
    return guarded([&] { return vx::defaultEngine().result(h, job, reply, size); });
}
VX_EXPORT int32_t VX_CALL visaWatch(int32_t h, const char* command, int32_t periodMs) {
    return guarded([&] { return vx::defaultEngine().watch(h, command, periodMs); });
}
VX_EXPORT int32_t VX_CALL visaWatchRead(int32_t h, int32_t watch, char* reply, int32_t size) {
    return guarded([&] { return vx::defaultEngine().watchRead(h, watch, reply, size); });
}
VX_EXPORT int32_t VX_CALL visaWatchAge(int32_t h, int32_t watch) {
    return guarded([&] { return vx::defaultEngine().watchAge(h, watch); });
}
VX_EXPORT int32_t VX_CALL visaLastError(int32_t h, char* text, int32_t size) {
    return guarded([&] { return vx::defaultEngine().lastError(h, text, size); });
}
VX_EXPORT int32_t VX_CALL visaClose(int32_t h) {
    return guarded([&] { return vx::defaultEngine().close(h); });
}
VX_EXPORT int32_t VX_CALL visaCloseAll(int32_t waitMs) {
    return guarded([&] { return vx::defaultEngine().closeAll(waitMs); });
}
VX_EXPORT int32_t VX_CALL visaField(const char* text, int32_t index, double* value) {
    if (text == nullptr || value == nullptr) return 0;
    return vx::parseField(text, index, value) ? 1 : 0;
}
VX_EXPORT int32_t VX_CALL visaVersion() { return vx::capl::kDllVersion; }

// Type codes from the CANoe help: L = long (32 bit), C = char (arrays only), F - 128 = double by
// reference. arrayDims gives the dimension count of each parameter.
static DllInfo4 table[] = {
    {"CDLL_VERSION", reinterpret_cast<Function>(2), "", "", 1, 0xabcd, "CDLL_EXP", {}, {}},
    {"visaOpen", fn(visaOpen), "VISA", "Opens a VISA resource; returns a handle (1..8) or an error",
     'L', 2, "CC", {1, 1}, {"resource", "options"}},
    {"visaState", fn(visaState), "VISA", "0 opening, 1 ready, or the error that ended the session",
     'L', 1, "L", {0}, {"handle"}},
    {"visaWrite", fn(visaWrite), "VISA", "Queues a write; returns a job id", 'L', 2, "LC", {0, 1},
     {"handle", "command"}},
    {"visaQuery", fn(visaQuery), "VISA", "Queues a write and a read; returns a job id", 'L', 2, "LC",
     {0, 1}, {"handle", "command"}},
    {"visaRead", fn(visaRead), "VISA", "Queues a read without a write; returns a job id", 'L', 1, "L",
     {0}, {"handle"}},
    {"visaResult", fn(visaResult), "VISA", "0 pending, 1 done (reply copied), or an error", 'L', 4,
     "LLCL", {0, 0, 1, 0}, {"handle", "jobId", "reply", "size"}},
    {"visaWatch", fn(visaWatch), "VISA", "Repeats a query every periodMs; returns a watch id", 'L', 3,
     "LCL", {0, 1, 0}, {"handle", "command", "periodMs"}},
    {"visaWatchRead", fn(visaWatchRead), "VISA",
     "Copies the latest reading; returns its number, 0 if none yet, or an error", 'L', 4, "LLCL",
     {0, 0, 1, 0}, {"handle", "watchId", "reply", "size"}},
    {"visaWatchAge", fn(visaWatchAge), "VISA", "Milliseconds since the latest reading, or an error",
     'L', 2, "LL", {0, 0}, {"handle", "watchId"}},
    {"visaLastError", fn(visaLastError), "VISA", "Copies the last error text; returns its code", 'L',
     3, "LCL", {0, 1, 0}, {"handle", "text", "size"}},
    {"visaClose", fn(visaClose), "VISA", "Closes a session without waiting", 'L', 1, "L", {0},
     {"handle"}},
    {"visaCloseAll", fn(visaCloseAll), "VISA",
     "Closes all sessions and waits up to waitMs; returns how many it closed", 'L', 1, "L", {0},
     {"waitMs"}},
    {"visaField", fn(visaField), "VISA", "1 if field index (from 0) of a reply is a number, else 0",
     'L', 3, {'C', 'L', kRefDouble}, {1, 0, 0}, {"text", "index", "value"}},
    {"visaVersion", fn(visaVersion), "VISA", "Version number of this DLL", 'L', 0, "", {}, {}},
    {},
};
DllInfo4* caplDllTable4 = table;
