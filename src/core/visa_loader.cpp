#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "core/visa_api.h"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace vx {
namespace {

#if defined(_WIN32)
using LibHandle = HMODULE;
#if defined(_WIN64)
const char* const kDefaultLibrary = "visa64.dll";
#else
const char* const kDefaultLibrary = "visa32.dll";
#endif
LibHandle openLibrary(const char* name) { return LoadLibraryA(name); }
void* findSymbol(LibHandle lib, const char* name) {
    return reinterpret_cast<void*>(GetProcAddress(lib, name));
}
#else
using LibHandle = void*;
const char* const kDefaultLibrary = "libvisa.so";
LibHandle openLibrary(const char* name) { return dlopen(name, RTLD_NOW | RTLD_LOCAL); }
void* findSymbol(LibHandle lib, const char* name) { return dlsym(lib, name); }
#endif

std::once_flag gOnce;
VisaApi gApi;
const VisaApi* gResult = nullptr;
char gError[256] = "";

template <typename Fn>
bool bind(LibHandle lib, const char* name, Fn& slot) {
    void* sym = findSymbol(lib, name);
    if (sym == nullptr) {
        std::snprintf(gError, sizeof gError, "VISA library has no function %s", name);
        return false;
    }
    slot = reinterpret_cast<Fn>(sym);
    return true;
}

void load() {
    // VX_VISA_LIBRARY picks a specific VISA library, e.g. a vendor DLL that is not the system default.
    const char* name = std::getenv("VX_VISA_LIBRARY");
    if (name == nullptr || *name == '\0') name = kDefaultLibrary;
    LibHandle lib = openLibrary(name);
    if (lib == nullptr) {
        std::snprintf(gError, sizeof gError, "VISA is not installed (could not load %s)", name);
        return;
    }
    VisaApi api{};
    if (!bind(lib, "viOpenDefaultRM", api.openDefaultRM) || !bind(lib, "viOpen", api.open) ||
        !bind(lib, "viClose", api.close) || !bind(lib, "viWrite", api.write) ||
        !bind(lib, "viRead", api.read) || !bind(lib, "viSetAttribute", api.setAttribute) ||
        !bind(lib, "viGetAttribute", api.getAttribute) || !bind(lib, "viStatusDesc", api.statusDesc) ||
        !bind(lib, "viFlush", api.flush)) {
        return;  // the library stays loaded; it is tiny and the process keeps the error
    }
    gApi = api;
    gResult = &gApi;
}

}  // namespace

const VisaApi* loadSystemVisa(char* err, size_t errSize) {
    std::call_once(gOnce, load);
    if (gResult == nullptr && err != nullptr && errSize > 0) std::snprintf(err, errSize, "%s", gError);
    return gResult;
}

}  // namespace vx
