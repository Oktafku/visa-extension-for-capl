#include "core/engine.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace vx {
namespace {

// Length of `s` if a NUL appears within `max` bytes, else -1. CAPL arrays carry no length,
// so every incoming string is scanned with a bound.
int boundedLen(const char* s, int max) {
    for (int i = 0; i < max; ++i)
        if (s[i] == '\0') return i;
    return -1;
}

void copyOut(char* out, int32_t size, const char* text) {
    if (out == nullptr || size <= 0) return;
    size_t n = std::strlen(text);
    if (n > static_cast<size_t>(size - 1)) n = static_cast<size_t>(size - 1);
    std::memcpy(out, text, n);
    out[n] = '\0';
}

void copyIn(char* dst, size_t dstSize, const char* src) {
    std::snprintf(dst, dstSize, "%s", src);
}

int32_t visaError(const VisaApi& api, ViSession vi, ViStatus st, const char* what, char* errText) {
    char desc[256] = "";
    if (api.statusDesc(vi, st, desc) < 0) desc[0] = '\0';
    std::snprintf(errText, 256, "%s failed (VISA 0x%08X): %.200s", what, static_cast<unsigned>(st), desc);
    return st == VI_ERROR_TMO ? kErrTimeout : kErrVisa;
}

// Longest quiet period the worker waits for after a timeout before it sends the next command.
constexpr uint32_t kMaxResyncMs = 1000;
// Quiet period after a reply that did not fit: its rest is normally already on the way.
constexpr uint32_t kOverflowResyncMs = 50;

bool endsWithSocket(const char* resource) {
    const size_t n = std::strlen(resource);
    const char* suffix = "::SOCKET";
    const size_t k = std::strlen(suffix);
    if (n < k) return false;
    for (size_t i = 0; i < k; ++i)
        if (std::toupper(static_cast<unsigned char>(resource[n - k + i])) != suffix[i]) return false;
    return true;
}

// Reads and drops input until a read stays empty for quietMs (0: only what has already arrived), then
// restores the session timeout. Bounded, so a device that never stops sending cannot hold the worker.
ViStatus drainInput(const VisaApi& api, ViSession vi, uint32_t quietMs, uint32_t timeoutMs) {
    ViStatus st = api.setAttribute(vi, VI_ATTR_TMO_VALUE, quietMs);
    if (st < 0) return st;
    unsigned char scratch[256];
    for (int i = 0; i < 64; ++i) {
        ViUInt32 got = 0;
        if (api.read(vi, scratch, sizeof scratch, &got) < 0 && got == 0) break;  // quiet, or an error
    }
    return api.setAttribute(vi, VI_ATTR_TMO_VALUE, timeoutMs);
}

}  // namespace

Engine::Engine(VisaProvider provider) : provider_(provider) {}

Engine::~Engine() {
    closeAll(10000);
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& s : sessions_)
        if (s.thread.joinable()) s.thread.join();  // workers no longer need the lock once Done
}

void Engine::setError(Session& s, int32_t code, const char* text) {
    s.errCode = code;
    copyIn(s.errText, sizeof s.errText, text);
}

int32_t Engine::open(const char* resource, const char* options) {
    SessionOptions opt;
    char err[200] = "";
    const int rlen = resource ? boundedLen(resource, static_cast<int>(sizeof(Session::resource))) : 0;
    std::unique_lock<std::mutex> lock(mutex_);
    if (rlen <= 0) {
        globalErr_ = kErrBadArg;
        copyIn(globalErrText_, sizeof globalErrText_,
               rlen == 0 ? "resource name is empty" : "resource name is too long");
        return kErrBadArg;
    }
    if (!parseOptions(options, opt, err, sizeof err)) {
        globalErr_ = kErrBadArg;
        copyIn(globalErrText_, sizeof globalErrText_, err);
        return kErrBadArg;
    }
    int index = -1;
    for (int i = 0; i < kMaxSessions && index < 0; ++i)
        if (sessions_[i].state == State::Free || sessions_[i].state == State::Done) index = i;
    if (index < 0) {
        globalErr_ = kErrNoSession;
        copyIn(globalErrText_, sizeof globalErrText_, "all instrument sessions are in use");
        return kErrNoSession;
    }
    Session& s = sessions_[index];
    if (s.thread.joinable()) s.thread.join();  // a Done worker has already released the lock for good
    s.stop = false;
    std::memcpy(s.resource, resource, static_cast<size_t>(rlen) + 1);
    s.options = opt;
    s.queueHead = 0;
    s.queueCount = 0;
    s.resultNext = 0;
    for (auto& r : s.results) r.id = 0;
    for (auto& w : s.watches) w.active = false;
    s.nextJobId = 1;
    s.currentJob = 0;
    s.errCode = 0;
    s.errText[0] = '\0';
    s.state = State::Opening;
    try {
        s.thread = std::thread(&Engine::worker, this, index);
    } catch (...) {
        s.state = State::Free;
        globalErr_ = kErrNoSession;
        copyIn(globalErrText_, sizeof globalErrText_, "could not start a worker thread");
        return kErrNoSession;
    }
    return index + 1;
}

Engine::Session* Engine::sessionFor(int32_t h, int32_t& err) {
    if (h < 1 || h > kMaxSessions) {
        err = kErrBadHandle;
        return nullptr;
    }
    Session& s = sessions_[h - 1];
    switch (s.state) {
        case State::Free: err = kErrBadHandle; return nullptr;
        case State::Closing:
        case State::Done: err = kErrClosed; return nullptr;
        case State::Failed: err = kErrNotReady; return &s;
        default: err = 0; return &s;
    }
}

int32_t Engine::state(int32_t h) {
    std::lock_guard<std::mutex> lock(mutex_);
    int32_t err = 0;
    Session* s = sessionFor(h, err);
    if (s == nullptr) return err;
    if (s->state == State::Failed) return s->errCode;
    return s->state == State::Ready ? 1 : 0;
}

int32_t Engine::submit(int32_t h, Kind kind, const char* command) {
    int len = 0;
    if (kind != Kind::Read) {
        if (command == nullptr) return kErrBadArg;
        len = boundedLen(command, kTextSize);
        if (len < 0) return kErrBadArg;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    int32_t err = 0;
    Session* s = sessionFor(h, err);
    if (s == nullptr || err != 0) return err;
    if (s->queueCount >= kMaxJobs) {
        setError(*s, kErrQueueFull, "job queue is full; wait for results before sending more");
        return kErrQueueFull;
    }
    Job& j = s->queue[(s->queueHead + s->queueCount) % kMaxJobs];
    j.id = s->nextJobId;
    s->nextJobId = s->nextJobId == INT32_MAX ? 1 : s->nextJobId + 1;
    j.kind = kind;
    if (len > 0) std::memcpy(j.text, command, static_cast<size_t>(len));
    j.text[len] = '\0';
    ++s->queueCount;
    s->cv.notify_one();
    return j.id;
}

int32_t Engine::write(int32_t h, const char* command) { return submit(h, Kind::Write, command); }
int32_t Engine::query(int32_t h, const char* command) { return submit(h, Kind::Query, command); }
int32_t Engine::read(int32_t h) { return submit(h, Kind::Read, nullptr); }

int32_t Engine::result(int32_t h, int32_t job, char* out, int32_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    int32_t err = 0;
    Session* s = sessionFor(h, err);
    if (s == nullptr) return err;
    if (job <= 0) return kErrUnknownJob;
    if (s->currentJob == job) return kPending;
    for (int i = 0; i < s->queueCount; ++i)
        if (s->queue[(s->queueHead + i) % kMaxJobs].id == job)
            return s->state == State::Failed ? s->errCode : kPending;  // a failed session never runs it
    for (const auto& r : s->results) {
        if (r.id != job) continue;
        copyOut(out, size, r.text);
        return r.status;
    }
    return kErrUnknownJob;
}

int32_t Engine::watch(int32_t h, const char* command, int32_t periodMs) {
    if (command == nullptr || periodMs < 1) return kErrBadArg;
    const int len = boundedLen(command, kTextSize);
    if (len <= 0) return kErrBadArg;
    std::lock_guard<std::mutex> lock(mutex_);
    int32_t err = 0;
    Session* s = sessionFor(h, err);
    if (s == nullptr || err != 0) return err;
    for (int i = 0; i < kMaxWatches; ++i) {
        Watch& w = s->watches[i];
        if (w.active) continue;
        w.active = true;
        w.periodMs = periodMs;
        w.nextDue = Clock::now();
        std::memcpy(w.command, command, static_cast<size_t>(len) + 1);
        w.last[0] = '\0';
        w.seq = 0;
        w.status = 0;
        s->cv.notify_one();
        return i + 1;
    }
    setError(*s, kErrQueueFull, "all watches of this session are in use");
    return kErrQueueFull;
}

int32_t Engine::watchRead(int32_t h, int32_t w, char* out, int32_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    int32_t err = 0;
    Session* s = sessionFor(h, err);
    if (s == nullptr || err != 0) return err;
    if (w < 1 || w > kMaxWatches || !s->watches[w - 1].active) return kErrBadArg;
    const Watch& wt = s->watches[w - 1];
    if (wt.status < 0) return wt.status;
    if (wt.seq == 0) return 0;
    copyOut(out, size, wt.last);
    return wt.seq;
}

int32_t Engine::watchAge(int32_t h, int32_t w) {
    std::lock_guard<std::mutex> lock(mutex_);
    int32_t err = 0;
    Session* s = sessionFor(h, err);
    if (s == nullptr || err != 0) return err;
    if (w < 1 || w > kMaxWatches || !s->watches[w - 1].active) return kErrBadArg;
    const Watch& wt = s->watches[w - 1];
    if (wt.seq == 0) return kErrNotReady;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - wt.lastGood).count();
    return static_cast<int32_t>(std::min<long long>(ms, INT32_MAX));
}

int32_t Engine::lastError(int32_t h, char* out, int32_t size) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (h == 0) {
        copyOut(out, size, globalErrText_);
        return globalErr_;
    }
    if (h < 1 || h > kMaxSessions || sessions_[h - 1].state == State::Free) return kErrBadHandle;
    copyOut(out, size, sessions_[h - 1].errText);
    return sessions_[h - 1].errCode;
}

int32_t Engine::close(int32_t h) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (h < 1 || h > kMaxSessions || sessions_[h - 1].state == State::Free) return kErrBadHandle;
    Session& s = sessions_[h - 1];
    if (s.state == State::Closing || s.state == State::Done) return 0;
    s.stop = true;
    s.state = State::Closing;
    s.cv.notify_one();
    return 0;
}

int32_t Engine::closeAll(int32_t waitMs) {
    std::unique_lock<std::mutex> lock(mutex_);
    int32_t closed = 0;
    for (auto& s : sessions_) {
        if (s.state != State::Opening && s.state != State::Ready && s.state != State::Failed) continue;
        s.stop = true;
        s.state = State::Closing;
        s.cv.notify_one();
        ++closed;
    }
    if (waitMs > 0) {
        doneCv_.wait_for(lock, std::chrono::milliseconds(waitMs), [this] {
            return std::none_of(sessions_, sessions_ + kMaxSessions,
                                [](const Session& s) { return s.state == State::Closing; });
        });
    }
    return closed;
}

void Engine::worker(int index) {
    Session& s = sessions_[index];  // resource and options are fixed until this thread is joined
    char err[256] = "";
    ViSession rm = 0;
    Conn c{provider_(err, sizeof err), 0, s.options, false, 0};
    bool ready = false;

    auto fail = [&](int32_t code, const char* text) {
        std::lock_guard<std::mutex> lock(mutex_);
        setError(s, code, text);
        if (!s.stop) s.state = State::Failed;
    };

    if (c.api == nullptr) {
        fail(kErrNoVisa, err);
    } else {
        ViStatus st = c.api->openDefaultRM(&rm);
        if (st < 0) {
            rm = 0;
            fail(visaError(*c.api, 0, st, "viOpenDefaultRM", err), err);
        } else if ((st = c.api->open(rm, s.resource, 0, 0, &c.vi)) < 0) {
            c.vi = 0;
            fail(visaError(*c.api, rm, st, "viOpen", err), err);
        } else if (!configure(c, s.resource, err)) {
            fail(kErrVisa, err);
        } else {
            ready = true;
        }
    }

    std::unique_lock<std::mutex> lock(mutex_);
    if (ready && !s.stop) s.state = State::Ready;
    if (ready) serve(s, c, lock);
    s.cv.wait(lock, [&s] { return s.stop; });
    lock.unlock();

    if (c.api != nullptr) {
        if (c.vi != 0) c.api->close(c.vi);
        if (rm != 0) c.api->close(rm);
    }
    lock.lock();
    s.state = State::Done;
    doneCv_.notify_all();
}

bool Engine::configure(Conn& c, const char* resource, char* err) {
    const VisaApi& api = *c.api;
    const ViSession vi = c.vi;
    const SessionOptions& o = c.opt;
    struct Setting {
        ViAttr attr;
        ViAttrState value;
        const char* name;
    };
    auto apply = [&](const Setting& set) {
        const ViStatus st = api.setAttribute(vi, set.attr, set.value);
        if (st < 0) visaError(api, vi, st, set.name, err);
        return st >= 0;
    };
    if (!apply({VI_ATTR_TMO_VALUE, o.timeoutMs, "set timeout"})) return false;

    uint16_t intf = 0;
    const bool serial = api.getAttribute(vi, VI_ATTR_INTF_TYPE, &intf) >= 0 && intf == VI_INTF_ASRL;
    c.stream = serial || endsWithSocket(resource);
    if (serial) {
        const Setting serial[] = {
            {VI_ATTR_ASRL_BAUD, o.baud, "set baud rate"},
            {VI_ATTR_ASRL_DATA_BITS, o.dataBits, "set data bits"},
            {VI_ATTR_ASRL_PARITY, o.parity, "set parity"},
            {VI_ATTR_ASRL_STOP_BITS, o.stopBits, "set stop bits"},
            {VI_ATTR_ASRL_FLOW_CNTRL, o.flow, "set flow control"},
            {VI_ATTR_ASRL_END_IN, o.readTerm >= 0 ? VI_ASRL_END_TERMCHAR : VI_ASRL_END_NONE, "set read end"},
            // The DLL appends the write terminator itself, so VISA must not add one.
            {VI_ATTR_ASRL_END_OUT, VI_ASRL_END_NONE, "set write end"},
        };
        for (const auto& set : serial)
            if (!apply(set)) return false;
        api.flush(vi, VI_READ_BUF_DISCARD | VI_IO_IN_BUF_DISCARD);  // drop stale bytes; failure is harmless
    }
    if (o.readTerm >= 0) {
        if (!apply({VI_ATTR_TERMCHAR, static_cast<ViAttrState>(o.readTerm), "set termination character"}))
            return false;
        return apply({VI_ATTR_TERMCHAR_EN, VI_TRUE, "enable termination character"});
    }
    return apply({VI_ATTR_TERMCHAR_EN, VI_FALSE, "disable termination character"});
}

void Engine::serve(Session& s, Conn& c, std::unique_lock<std::mutex>& lock) {
    Job job;
    char reply[kTextSize];
    char err[256];
    for (;;) {
        if (s.queueCount > 0) {
            std::memcpy(&job, &s.queue[s.queueHead], sizeof job);
            s.queueHead = (s.queueHead + 1) % kMaxJobs;
            --s.queueCount;
            // After close, queued writes still go out (for example a final stop command); results of
            // queries and reads could no longer be collected, so those are skipped.
            if (s.stop && job.kind != Kind::Write) continue;
            s.currentJob = job.id;
            lock.unlock();
            const int32_t status = execute(c, job, reply, err);
            lock.lock();
            Result& r = s.results[s.resultNext];
            s.resultNext = (s.resultNext + 1) % kMaxResults;
            r.id = job.id;
            r.status = status;
            copyIn(r.text, sizeof r.text, status == kDone ? reply : "");
            if (status < 0) setError(s, status, err);
            s.currentJob = 0;
            continue;
        }
        if (s.stop) return;

        const auto now = Clock::now();
        int due = -1;
        auto next = Clock::time_point::max();
        for (int i = 0; i < kMaxWatches; ++i) {
            const Watch& w = s.watches[i];
            if (!w.active) continue;
            if (w.nextDue <= now && (due < 0 || w.nextDue < s.watches[due].nextDue)) due = i;
            next = std::min(next, w.nextDue);
        }
        if (due < 0) {
            if (next == Clock::time_point::max()) s.cv.wait(lock);
            else s.cv.wait_until(lock, next);
            continue;
        }

        job.id = 0;
        job.kind = Kind::Query;
        std::memcpy(job.text, s.watches[due].command, sizeof job.text);
        lock.unlock();
        const int32_t status = execute(c, job, reply, err);
        lock.lock();
        Watch& w = s.watches[due];
        if (status == kDone) {
            copyIn(w.last, sizeof w.last, reply);
            w.seq = w.seq == INT32_MAX ? 1 : w.seq + 1;
            w.status = 0;
            w.lastGood = Clock::now();
        } else {
            w.status = status;
            setError(s, status, err);
        }
        w.nextDue = Clock::now() + std::chrono::milliseconds(w.periodMs);
    }
}

int32_t Engine::execute(Conn& c, const Job& job, char* reply, char* err) {
    const VisaApi& api = *c.api;
    reply[0] = '\0';
    err[0] = '\0';
    if (job.kind != Kind::Read) {
        if (c.stream) {
            // A late or unsolicited answer must not be taken for the answer to this command.
            const ViStatus st = drainInput(api, c.vi, c.resyncMs, c.opt.timeoutMs);
            c.resyncMs = 0;
            if (st < 0) return visaError(api, c.vi, st, "drain input", err);
        }
        unsigned char buf[kTextSize + 2];
        const size_t len = std::strlen(job.text);
        std::memcpy(buf, job.text, len);
        std::memcpy(buf + len, c.opt.term, static_cast<size_t>(c.opt.termLen));
        const size_t n = len + static_cast<size_t>(c.opt.termLen);
        if (n > 0) {
            ViUInt32 written = 0;
            const ViStatus st = api.write(c.vi, buf, static_cast<ViUInt32>(n), &written);
            if (st < 0) return visaError(api, c.vi, st, "write", err);
        }
        if (job.kind == Kind::Write) return kDone;
    }

    const size_t cap = kTextSize - 1;
    size_t total = 0;
    for (;;) {
        ViUInt32 got = 0;
        const ViStatus st = api.read(c.vi, reinterpret_cast<unsigned char*>(reply) + total,
                                     static_cast<ViUInt32>(cap - total), &got);
        total += std::min<size_t>(got, cap - total);
        if (st == VI_ERROR_TMO && c.opt.readTerm < 0 && total > 0) break;  // no terminator: ends at the timeout
        if (st < 0) {
            reply[0] = '\0';
            c.resyncMs = std::min(c.opt.timeoutMs, kMaxResyncMs);
            return visaError(api, c.vi, st, "read", err);
        }
        if (st != VI_SUCCESS_MAX_CNT) break;  // terminator or END seen
        if (total >= cap) {
            c.resyncMs = kOverflowResyncMs;  // the rest of this reply is dropped before the next command
            break;
        }
    }
    while (total > 0) {
        const unsigned char last = static_cast<unsigned char>(reply[total - 1]);
        if (last != '\r' && last != '\n' && !(c.opt.readTerm >= 0 && last == c.opt.readTerm)) break;
        --total;
    }
    reply[total] = '\0';
    return kDone;
}

Engine& defaultEngine() {
    static Engine* engine = new Engine(&loadSystemVisa);
    return *engine;
}

}  // namespace vx
