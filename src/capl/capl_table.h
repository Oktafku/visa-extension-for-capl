// The CAPL DLL interface: the export table layout CANoe and CANalyzer read, and the exported functions.
// The layout (CAPL_DLL_INFO4, 1-byte packing) is declared here from the CANoe help, so the repository
// needs no Vector header.
#pragma once

#include <cstdint>

#if defined(_WIN32)
#define VX_EXPORT extern "C" __declspec(dllexport)
#define VX_CALL __stdcall  // as in Vector's CAPL DLL sample; ignored on x64
#else
#define VX_EXPORT extern "C"
#define VX_CALL
#endif

namespace vx::capl {

constexpr int32_t kDllVersion = 1;  // returned by visaVersion()
constexpr int32_t kErrInternal = -6;  // an unexpected C++ exception, reported like a VISA error

// Runs f and turns any exception into kErrInternal, so no exception reaches CANoe.
template <typename F>
int32_t guarded(F&& f) noexcept {
    try {
        return f();
    } catch (...) {
        return kErrInternal;
    }
}

using Function = void(VX_CALL*)();

#pragma pack(push, 1)
struct DllInfo4 {
    char name[50];
    Function address;
    const char* category;
    const char* hint;
    char resultType;
    int parCount;
    char parTypes[64];
    unsigned char arrayDims[64];  // per parameter: 0 scalar, 1 one-dimensional array
    const char* parNames[64];
};
#pragma pack(pop)

static_assert(sizeof(DllInfo4) == (sizeof(void*) == 8 ? 719 : 451), "CAPL_DLL_INFO4 layout");

}  // namespace vx::capl

// CANoe finds the table through this exported pointer. The list ends with an empty row.
VX_EXPORT vx::capl::DllInfo4* caplDllTable4;

// CAPL "long" is 32 bit; char arrays arrive as pointers; "float&" is a pointer to a double.
VX_EXPORT int32_t VX_CALL visaOpen(const char* resource, const char* options);
VX_EXPORT int32_t VX_CALL visaState(int32_t h);
VX_EXPORT int32_t VX_CALL visaWrite(int32_t h, const char* command);
VX_EXPORT int32_t VX_CALL visaQuery(int32_t h, const char* command);
VX_EXPORT int32_t VX_CALL visaRead(int32_t h);
VX_EXPORT int32_t VX_CALL visaResult(int32_t h, int32_t job, char* reply, int32_t size);
VX_EXPORT int32_t VX_CALL visaWatch(int32_t h, const char* command, int32_t periodMs);
VX_EXPORT int32_t VX_CALL visaWatchRead(int32_t h, int32_t watch, char* reply, int32_t size);
VX_EXPORT int32_t VX_CALL visaWatchAge(int32_t h, int32_t watch);
VX_EXPORT int32_t VX_CALL visaLastError(int32_t h, char* text, int32_t size);
VX_EXPORT int32_t VX_CALL visaClose(int32_t h);
VX_EXPORT int32_t VX_CALL visaCloseAll(int32_t waitMs);
VX_EXPORT int32_t VX_CALL visaField(const char* text, int32_t index, double* value);
VX_EXPORT int32_t VX_CALL visaVersion();
