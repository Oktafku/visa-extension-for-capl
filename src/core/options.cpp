#include "core/options.h"

#include <cstdio>
#include <cstring>

namespace vx {
namespace {

struct Span {
    const char* p;
    size_t n;
};

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

Span trim(Span s) {
    while (s.n > 0 && isSpace(s.p[0])) { ++s.p; --s.n; }
    while (s.n > 0 && isSpace(s.p[s.n - 1])) --s.n;
    return s;
}

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool equals(Span s, const char* word) {
    const size_t n = std::strlen(word);
    if (s.n != n) return false;
    for (size_t i = 0; i < n; ++i)
        if (lower(s.p[i]) != word[i]) return false;
    return true;
}

bool parseUnsigned(Span s, uint32_t max, uint32_t& out) {
    if (s.n == 0 || s.n > 10) return false;
    uint64_t v = 0;
    for (size_t i = 0; i < s.n; ++i) {
        if (s.p[i] < '0' || s.p[i] > '9') return false;
        v = v * 10 + static_cast<uint64_t>(s.p[i] - '0');
    }
    if (v > max) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

int hexDigit(char c) {
    c = lower(c);
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// "0xNN" -> 0..255, otherwise -1.
int parseHexByte(Span s) {
    if (s.n != 4 || s.p[0] != '0' || lower(s.p[1]) != 'x') return -1;
    const int hi = hexDigit(s.p[2]);
    const int lo = hexDigit(s.p[3]);
    return (hi < 0 || lo < 0) ? -1 : hi * 16 + lo;
}

void setError(char* err, size_t errSize, const char* what, Span key, Span value) {
    if (err == nullptr || errSize == 0) return;
    std::snprintf(err, errSize, "%s '%.*s'%s%.*s%s", what, static_cast<int>(key.n), key.p,
                  value.n ? ": '" : "", static_cast<int>(value.n), value.p, value.n ? "'" : "");
}

bool applyTerm(Span v, SessionOptions& o) {
    if (equals(v, "cr")) { o.term[0] = '\r'; o.termLen = 1; return true; }
    if (equals(v, "lf")) { o.term[0] = '\n'; o.termLen = 1; return true; }
    if (equals(v, "crlf")) { o.term[0] = '\r'; o.term[1] = '\n'; o.termLen = 2; return true; }
    if (equals(v, "none")) { o.termLen = 0; return true; }
    const int b = parseHexByte(v);
    if (b < 0) return false;
    o.term[0] = static_cast<char>(b);
    o.termLen = 1;
    return true;
}

bool applyReadTerm(Span v, SessionOptions& o) {
    if (equals(v, "cr")) { o.readTerm = '\r'; return true; }
    if (equals(v, "lf")) { o.readTerm = '\n'; return true; }
    if (equals(v, "none")) { o.readTerm = -1; return true; }
    const int b = parseHexByte(v);
    if (b < 0) return false;
    o.readTerm = b;
    return true;
}

bool applyOption(Span key, Span v, SessionOptions& o, bool& readTermSet) {
    uint32_t n = 0;
    if (equals(key, "baud")) {
        if (!parseUnsigned(v, 10000000, n) || n == 0) return false;
        o.baud = n;
    } else if (equals(key, "databits")) {
        if (!parseUnsigned(v, 8, n) || n < 5) return false;
        o.dataBits = static_cast<uint16_t>(n);
    } else if (equals(key, "parity")) {
        if (equals(v, "none")) o.parity = 0;
        else if (equals(v, "odd")) o.parity = 1;
        else if (equals(v, "even")) o.parity = 2;
        else return false;
    } else if (equals(key, "stopbits")) {
        if (equals(v, "1")) o.stopBits = 10;
        else if (equals(v, "1.5")) o.stopBits = 15;
        else if (equals(v, "2")) o.stopBits = 20;
        else return false;
    } else if (equals(key, "flow")) {
        if (equals(v, "none")) o.flow = 0;
        else if (equals(v, "xonxoff")) o.flow = 1;
        else if (equals(v, "rtscts")) o.flow = 2;
        else return false;
    } else if (equals(key, "term")) {
        return applyTerm(v, o);
    } else if (equals(key, "readterm")) {
        readTermSet = true;
        return applyReadTerm(v, o);
    } else if (equals(key, "timeout")) {
        if (!parseUnsigned(v, 600000, n)) return false;
        o.timeoutMs = n;
    } else {
        return false;
    }
    return true;
}

bool isKnownKey(Span key) {
    static const char* const keys[] = {"baud", "databits", "parity", "stopbits",
                                       "flow", "term",     "readterm", "timeout"};
    for (const char* k : keys)
        if (equals(key, k)) return true;
    return false;
}

}  // namespace

bool parseOptions(const char* text, SessionOptions& out, char* err, size_t errSize) {
    out = SessionOptions{};
    if (err != nullptr && errSize > 0) err[0] = '\0';
    bool readTermSet = false;
    const char* p = text ? text : "";
    while (*p != '\0') {
        const char* end = std::strchr(p, ';');
        const size_t len = end ? static_cast<size_t>(end - p) : std::strlen(p);
        const Span item = trim({p, len});
        p += len + (end ? 1 : 0);
        if (item.n == 0) continue;

        const char* eq = static_cast<const char*>(std::memchr(item.p, '=', item.n));
        if (eq == nullptr) {
            setError(err, errSize, "missing '=' in option", item, {"", 0});
            return false;
        }
        const Span key = trim({item.p, static_cast<size_t>(eq - item.p)});
        const Span value = trim({eq + 1, item.n - static_cast<size_t>(eq - item.p) - 1});
        if (!isKnownKey(key)) {
            setError(err, errSize, "unknown option", key, {"", 0});
            return false;
        }
        if (!applyOption(key, value, out, readTermSet)) {
            setError(err, errSize, "bad value for", key, value);
            return false;
        }
    }
    if (!readTermSet) out.readTerm = out.termLen > 0 ? static_cast<unsigned char>(out.term[out.termLen - 1]) : '\n';
    return true;
}

}  // namespace vx
