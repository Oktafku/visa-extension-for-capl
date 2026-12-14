#include "fake_visa.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

using namespace vx;

namespace fake {
namespace {

using Clock = std::chrono::steady_clock;

struct Pending {
    std::string bytes;
    Clock::time_point readyAt;
};

std::mutex m;
std::condition_variable cv;
Instrument inst;
std::vector<std::string> writeLog;
std::map<ViSession, std::map<ViAttr, uint64_t>> attrs;
std::map<ViSession, std::deque<Pending>> pending;
std::map<ViSession, bool> isSerial;
ViSession lastSession = 0;
ViSession nextSession = 100;
int commandCount = 0;
int open = 0;
bool holding = false;

uint64_t attrOf(ViSession vi, ViAttr a, uint64_t dflt) {
    auto s = attrs.find(vi);
    if (s == attrs.end()) return dflt;
    auto it = s->second.find(a);
    return it == s->second.end() ? dflt : it->second;
}

ViStatus VI_CALL fOpenDefaultRM(ViSession* rm) {
    *rm = 1;
    return VI_SUCCESS;
}

ViStatus VI_CALL fOpen(ViSession, const char* resource, ViUInt32, ViUInt32, ViSession* vi) {
    std::unique_lock<std::mutex> lock(m);
    cv.wait(lock, [] { return !holding; });
    if (inst.failOpen) return static_cast<ViStatus>(0xBFFF0011);
    *vi = nextSession++;
    lastSession = *vi;
    isSerial[*vi] = std::strncmp(resource, "ASRL", 4) == 0;
    ++open;
    return VI_SUCCESS;
}

ViStatus VI_CALL fClose(ViObject obj) {
    std::lock_guard<std::mutex> lock(m);
    if (obj != 1) --open;
    return VI_SUCCESS;
}

ViStatus VI_CALL fWrite(ViSession vi, const unsigned char* buf, ViUInt32 count, ViUInt32* written) {
    std::lock_guard<std::mutex> lock(m);
    std::string raw(reinterpret_cast<const char*>(buf), count);
    writeLog.push_back(raw);
    *written = count;
    std::string cmd = raw;
    while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r')) cmd.pop_back();
    ++commandCount;
    if (inst.dropEvery > 0 && commandCount % inst.dropEvery == 0) return VI_SUCCESS;
    if (!inst.respond) return VI_SUCCESS;
    auto reply = inst.respond(cmd);
    if (!reply) return VI_SUCCESS;
    pending[vi].push_back({*reply + inst.replyTerm, Clock::now() + std::chrono::milliseconds(inst.replyDelayMs)});
    cv.notify_all();
    return VI_SUCCESS;
}

ViStatus VI_CALL fRead(ViSession vi, unsigned char* buf, ViUInt32 count, ViUInt32* got) {
    std::unique_lock<std::mutex> lock(m);
    *got = 0;
    const auto timeout = std::chrono::milliseconds(attrOf(vi, VI_ATTR_TMO_VALUE, 2000));
    const auto deadline = Clock::now() + timeout;
    for (;;) {
        auto& q = pending[vi];
        if (!q.empty() && q.front().readyAt <= Clock::now()) break;
        const auto wakeAt = q.empty() ? deadline : std::min(deadline, q.front().readyAt);
        if (Clock::now() >= deadline) return VI_ERROR_TMO;
        cv.wait_until(lock, wakeAt);
    }
    auto& front = pending[vi].front();
    size_t n = std::min<size_t>(count, front.bytes.size());
    if (inst.chunk > 0) n = std::min(n, inst.chunk);
    std::memcpy(buf, front.bytes.data(), n);
    *got = static_cast<ViUInt32>(n);
    front.bytes.erase(0, n);
    const bool moreInThisReply = !front.bytes.empty();
    if (!moreInThisReply) pending[vi].pop_front();
    const bool termEnabled = attrOf(vi, VI_ATTR_TERMCHAR_EN, 0) != 0;
    const char term = static_cast<char>(attrOf(vi, VI_ATTR_TERMCHAR, '\n'));
    if (termEnabled && n > 0 && static_cast<char>(buf[n - 1]) == term) return VI_SUCCESS_TERM_CHAR;
    if (moreInThisReply) return VI_SUCCESS_MAX_CNT;
    if (inst.endIndicator) return VI_SUCCESS;  // END of message
    cv.wait_until(lock, deadline, [] { return false; });
    return VI_ERROR_TMO;  // no END on this line: the read runs into the timeout with the bytes it has
}

ViStatus VI_CALL fSetAttribute(ViObject obj, ViAttr a, ViAttrState v) {
    std::lock_guard<std::mutex> lock(m);
    attrs[obj][a] = v;
    return VI_SUCCESS;
}

ViStatus VI_CALL fGetAttribute(ViObject obj, ViAttr a, void* out) {
    std::lock_guard<std::mutex> lock(m);
    if (a == VI_ATTR_INTF_TYPE) {
        const uint16_t type = isSerial[obj] ? VI_INTF_ASRL : 6;
        std::memcpy(out, &type, sizeof type);
        return VI_SUCCESS;
    }
    return static_cast<ViStatus>(0xBFFF001D);  // attribute not supported
}

ViStatus VI_CALL fStatusDesc(ViObject, ViStatus status, char desc[256]) {
    std::snprintf(desc, 256, "fake status 0x%08X", static_cast<unsigned>(status));
    return VI_SUCCESS;
}

ViStatus VI_CALL fFlush(ViSession, uint16_t) { return VI_SUCCESS; }

const VisaApi api = {fOpenDefaultRM, fOpen, fClose, fWrite, fRead, fSetAttribute, fGetAttribute, fStatusDesc, fFlush};

}  // namespace

void reset(const Instrument& instrument) {
    std::lock_guard<std::mutex> lock(m);
    inst = instrument;
    writeLog.clear();
    attrs.clear();
    pending.clear();
    isSerial.clear();
    lastSession = 0;
    commandCount = 0;
    open = 0;
    holding = false;
}

void push(const std::string& unsolicited) {
    std::lock_guard<std::mutex> lock(m);
    pending[lastSession].push_back({unsolicited + inst.replyTerm, Clock::now()});
    cv.notify_all();
}

void setReplyDelay(int ms) {
    std::lock_guard<std::mutex> lock(m);
    inst.replyDelayMs = ms;
}

void holdOpen(bool hold) {
    std::lock_guard<std::mutex> lock(m);
    holding = hold;
    cv.notify_all();
}

const VisaApi* provider(char*, size_t) { return &api; }

const VisaApi* missingProvider(char* err, size_t errSize) {
    std::snprintf(err, errSize, "VISA is not installed (fake)");
    return nullptr;
}

std::vector<std::string> writes() {
    std::lock_guard<std::mutex> lock(m);
    return writeLog;
}

bool hasAttr(ViAttr a) {
    std::lock_guard<std::mutex> lock(m);
    auto s = attrs.find(lastSession);
    return s != attrs.end() && s->second.count(a) > 0;
}

uint64_t attr(ViAttr a) {
    std::lock_guard<std::mutex> lock(m);
    return attrOf(lastSession, a, 0);
}

int openSessions() {
    std::lock_guard<std::mutex> lock(m);
    return open;
}

}  // namespace fake
