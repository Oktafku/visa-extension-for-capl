// Instrument sessions: one worker thread per session does all VISA I/O, so callers never block.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <climits>

#include "core/options.h"
#include "core/visa_api.h"

namespace vx {

constexpr int kMaxSessions = 8;
constexpr int kMaxJobs = 32;
constexpr int kMaxResults = 32;
constexpr int kMaxWatches = 16;
constexpr int kTextSize = 1024;

// Return codes shared with CAPL (see capl/VisaExtension.cin).
enum : int32_t {
    kPending = 0,
    kDone = 1,
    kErrBadHandle = -1,
    kErrNotReady = -2,
    kErrQueueFull = -3,
    kErrUnknownJob = -4,
    kErrTimeout = -5,
    kErrVisa = -6,
    kErrNoVisa = -7,
    kErrNoSession = -8,
    kErrBadArg = -9,
    kErrClosed = -10,
};

using VisaProvider = const VisaApi* (*)(char* err, size_t errSize);

class Engine {
public:
    explicit Engine(VisaProvider provider);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    int32_t open(const char* resource, const char* options);  // handle 1..kMaxSessions
    int32_t state(int32_t h);                                 // 0 opening, 1 ready, or error
    int32_t write(int32_t h, const char* command);            // job id
    int32_t query(int32_t h, const char* command);            // job id
    int32_t read(int32_t h);                                  // job id
    int32_t result(int32_t h, int32_t job, char* out, int32_t size);
    int32_t watch(int32_t h, const char* command, int32_t periodMs);  // watch id 1..kMaxWatches
    int32_t watchRead(int32_t h, int32_t w, char* out, int32_t size);
    int32_t watchAge(int32_t h, int32_t w);
    int32_t lastError(int32_t h, char* out, int32_t size);  // h == 0: errors from open()
    int32_t close(int32_t h);
    int32_t closeAll(int32_t waitMs);

private:
    using Clock = std::chrono::steady_clock;
    enum class State { Free, Opening, Ready, Failed, Closing, Done };
    enum class Kind : uint8_t { Write, Query, Read };

    struct Job {
        int32_t id;
        Kind kind;
        char text[kTextSize];
    };
    struct Result {
        int32_t id;
        int32_t status;
        char text[kTextSize];
    };
    struct Watch {
        bool active;
        int32_t periodMs;
        Clock::time_point nextDue;
        char command[kTextSize];
        char last[kTextSize];
        int32_t seq;
        int32_t status;
        Clock::time_point lastGood;
    };
    struct Session {
        State state = State::Free;
        std::thread thread;
        std::condition_variable cv;
        bool stop = false;
        char resource[256];
        SessionOptions options;
        Job queue[kMaxJobs];
        int queueHead = 0;
        int queueCount = 0;
        Result results[kMaxResults];
        int resultNext = 0;
        Watch watches[kMaxWatches];
        int32_t nextJobId = 1;
        int32_t currentJob = 0;
        int32_t errCode = 0;
        char errText[256];
    };

    // What a worker knows about its open VISA session. Only the worker thread touches it.
    struct Conn {
        const VisaApi* api;
        ViSession vi;
        SessionOptions opt;
        bool stream;        // serial port or raw TCP socket: input can arrive late and is drained
        uint32_t resyncMs;  // > 0: before the next write, drop input until the line is quiet this long
    };

    Session* sessionFor(int32_t h, int32_t& err);  // caller holds mutex_
    int32_t submit(int32_t h, Kind kind, const char* command);
    void worker(int index);
    void serve(Session& s, Conn& c, std::unique_lock<std::mutex>& lock);
    static bool configure(Conn& c, const char* resource, char* err);
    static int32_t execute(Conn& c, const Job& job, char* reply, char* err);
    static void setError(Session& s, int32_t code, const char* text);  // caller holds mutex_

    VisaProvider provider_;
    std::mutex mutex_;
    std::condition_variable doneCv_;
    Session sessions_[kMaxSessions];
    int32_t globalErr_ = 0;
    char globalErrText_[256] = "";
};

// Process-wide engine using the installed VISA library. Never destroyed, so worker threads can
// finish safely while the host process shuts down.
Engine& defaultEngine();

}  // namespace vx
