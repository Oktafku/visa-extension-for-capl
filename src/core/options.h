// Parsing of the options string passed to visaOpen, e.g. "baud=9600;parity=none;term=CRLF".
#pragma once

#include <cstddef>
#include <cstdint>

namespace vx {

struct SessionOptions {
    uint32_t baud = 9600;
    uint16_t dataBits = 8;
    uint16_t parity = 0;     // VISA values: 0 none, 1 odd, 2 even
    uint16_t stopBits = 10;  // VISA values: 10 = 1, 15 = 1.5, 20 = 2
    uint16_t flow = 0;       // VISA values: 0 none, 1 XON/XOFF, 2 RTS/CTS
    char term[3] = {'\n', 0, 0};
    int termLen = 1;         // bytes of term appended to each write
    int readTerm = '\n';     // byte that ends a reply, -1 for none
    uint32_t timeoutMs = 2000;
};

// Resets `out` to defaults, then applies `text`. A null or empty text keeps the defaults.
// Returns false and writes a message to `err` on an unknown key or a bad value.
bool parseOptions(const char* text, SessionOptions& out, char* err, size_t errSize);

}  // namespace vx
