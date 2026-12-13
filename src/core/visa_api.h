// The part of the VISA C API this project uses, declared here so that no vendor header is needed.
// Types and values follow the VISA specification (IVI Foundation VPP-4.3); every VISA implementation
// (NI-VISA, Keysight IO Libraries, R&S VISA) exports the same functions.
#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_WIN32) && !defined(_WIN64)
#define VI_CALL __stdcall
#else
#define VI_CALL
#endif

namespace vx {

using ViStatus = int32_t;
using ViUInt32 = uint32_t;
using ViSession = uint32_t;
using ViObject = uint32_t;
using ViAttr = uint32_t;
using ViAttrState = uintptr_t;  // 64-bit on 64-bit platforms, 32-bit otherwise (VISA spec)

constexpr ViStatus VI_SUCCESS = 0;
constexpr ViStatus VI_SUCCESS_TERM_CHAR = 0x3FFF0005;
constexpr ViStatus VI_SUCCESS_MAX_CNT = 0x3FFF0006;
constexpr ViStatus VI_ERROR_TMO = static_cast<ViStatus>(0xBFFF0015);

constexpr ViAttr VI_ATTR_TMO_VALUE = 0x3FFF001A;
constexpr ViAttr VI_ATTR_TERMCHAR = 0x3FFF0018;
constexpr ViAttr VI_ATTR_TERMCHAR_EN = 0x3FFF0038;
constexpr ViAttr VI_ATTR_INTF_TYPE = 0x3FFF0171;
constexpr ViAttr VI_ATTR_ASRL_BAUD = 0x3FFF0021;
constexpr ViAttr VI_ATTR_ASRL_DATA_BITS = 0x3FFF0022;
constexpr ViAttr VI_ATTR_ASRL_PARITY = 0x3FFF0023;
constexpr ViAttr VI_ATTR_ASRL_STOP_BITS = 0x3FFF0024;
constexpr ViAttr VI_ATTR_ASRL_FLOW_CNTRL = 0x3FFF0025;
constexpr ViAttr VI_ATTR_ASRL_END_IN = 0x3FFF00B3;
constexpr ViAttr VI_ATTR_ASRL_END_OUT = 0x3FFF00B4;

constexpr uint16_t VI_INTF_ASRL = 4;
constexpr ViAttrState VI_ASRL_END_NONE = 0;
constexpr ViAttrState VI_ASRL_END_TERMCHAR = 2;
constexpr uint16_t VI_READ_BUF_DISCARD = 4;
constexpr uint16_t VI_IO_IN_BUF_DISCARD = 64;
constexpr ViAttrState VI_TRUE = 1;
constexpr ViAttrState VI_FALSE = 0;

struct VisaApi {
    ViStatus(VI_CALL* openDefaultRM)(ViSession* rm);
    ViStatus(VI_CALL* open)(ViSession rm, const char* resource, ViUInt32 accessMode, ViUInt32 openTimeout,
                            ViSession* vi);
    ViStatus(VI_CALL* close)(ViObject obj);
    ViStatus(VI_CALL* write)(ViSession vi, const unsigned char* buf, ViUInt32 count, ViUInt32* written);
    ViStatus(VI_CALL* read)(ViSession vi, unsigned char* buf, ViUInt32 count, ViUInt32* got);
    ViStatus(VI_CALL* setAttribute)(ViObject obj, ViAttr attr, ViAttrState value);
    ViStatus(VI_CALL* getAttribute)(ViObject obj, ViAttr attr, void* value);
    ViStatus(VI_CALL* statusDesc)(ViObject obj, ViStatus status, char desc[256]);
    ViStatus(VI_CALL* flush)(ViSession vi, uint16_t mask);
};

// Loads the installed VISA library once (visa64.dll / visa32.dll on Windows, libvisa.so elsewhere).
// Returns nullptr and a message in `err` if no VISA is installed or a function is missing.
const VisaApi* loadSystemVisa(char* err, size_t errSize);

}  // namespace vx
