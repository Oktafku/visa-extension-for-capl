#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "core/engine.h"
#include "fake_visa.h"
#include "test.h"

using namespace vx;
using Clock = std::chrono::steady_clock;

namespace {

const char* kSocket = "TCPIP0::127.0.0.1::5025::SOCKET";

// The engine holds fixed tables (about 1 MB), so tests keep it on the heap.
std::unique_ptr<Engine> makeEngine(const fake::Instrument& inst, VisaProvider p = fake::provider) {
    fake::reset(inst);
    return std::make_unique<Engine>(p);
}

bool waitFor(const std::function<bool()>& pred, int ms = 2000) {
    const auto end = Clock::now() + std::chrono::milliseconds(ms);
    while (Clock::now() < end) {
        if (pred()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return pred();
}

int32_t waitResult(Engine& e, int32_t h, int32_t job, char* out, int32_t size, int ms = 3000) {
    int32_t r = kPending;
    waitFor([&] { return (r = e.result(h, job, out, size)) != kPending; }, ms);
    return r;
}

fake::Instrument echoInstrument() {
    fake::Instrument inst;
    inst.respond = [](const std::string& cmd) -> std::optional<std::string> {
        if (cmd == "*IDN?") return std::string("FAKE,CHAMBER,0,1");
        if (cmd == "PING?") return std::string("OK");
        if (cmd.size() > 0 && cmd.back() == '?') return std::string("REPLY:" + cmd);
        return std::nullopt;  // plain commands get no reply
    };
    return inst;
}

}  // namespace

TEST(open_becomes_ready) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    CHECK(h >= 1 && h <= kMaxSessions);
    CHECK(waitFor([&] { return e->state(h) == 1; }));
}

TEST(query_returns_reply) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    const int32_t job = e->query(h, "*IDN?");
    CHECK(job > 0);
    char out[64] = "";
    CHECK(waitResult(*e, h, job, out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "FAKE,CHAMBER,0,1") == 0);
    const auto w = fake::writes();
    CHECK(!w.empty() && w[0] == "*IDN?\n");
}

TEST(write_job_completes) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "term=CRLF");
    const int32_t job = e->write(h, "RUN 1");
    char out[16] = "x";
    CHECK(waitResult(*e, h, job, out, sizeof out) == kDone);
    CHECK(out[0] == '\0');
    const auto w = fake::writes();
    CHECK(!w.empty() && w[0] == "RUN 1\r\n");
}

TEST(job_ids_increase) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    const int32_t a = e->query(h, "PING?");
    const int32_t b = e->query(h, "PING?");
    CHECK(a > 0 && b > a);
}

TEST(chunked_reply_is_joined) {
    fake::Instrument inst = echoInstrument();
    inst.chunk = 3;
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    const int32_t job = e->query(h, "*IDN?");
    char out[64] = "";
    CHECK(waitResult(*e, h, job, out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "FAKE,CHAMBER,0,1") == 0);
}

TEST(reply_strips_terminators) {
    fake::Instrument inst;
    inst.respond = [](const std::string&) -> std::optional<std::string> { return std::string("VAL\r"); };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    char out[16] = "";
    CHECK(waitResult(*e, h, e->query(h, "X?"), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "VAL") == 0);
}

TEST(custom_read_terminator) {
    fake::Instrument inst;
    inst.replyTerm = 0x03;
    inst.respond = [](const std::string&) -> std::optional<std::string> { return std::string("\x02" "DATA"); };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "term=CR;readterm=0x03");
    char out[16] = "";
    CHECK(waitResult(*e, h, e->query(h, "X?"), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "\x02" "DATA") == 0);
    CHECK(fake::attr(VI_ATTR_TERMCHAR) == 3);
}

TEST(query_times_out_and_next_job_runs) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "timeout=100");
    const int32_t silent = e->query(h, "SILENT");  // no '?': the fake does not answer
    const int32_t ping = e->query(h, "PING?");
    char out[64] = "";
    CHECK(waitResult(*e, h, silent, out, sizeof out) == kErrTimeout);
    CHECK(waitResult(*e, h, ping, out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "OK") == 0);
    char err[256] = "";
    e->lastError(h, err, sizeof err);
    CHECK(std::strlen(err) > 0);
}

TEST(result_truncates_to_buffer) {
    fake::Instrument inst;
    inst.respond = [](const std::string&) -> std::optional<std::string> {
        return std::string("0123456789ABCDEFGHIJ0123456789ABCDEFGHIJ0123456789");
    };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    char out[9];
    std::memset(out, 'Z', sizeof out);
    char guard = 'G';
    CHECK(waitResult(*e, h, e->query(h, "X?"), out, 8) == kDone);
    CHECK(std::strlen(out) == 7);
    CHECK(std::strncmp(out, "0123456", 7) == 0);
    CHECK(out[8] == 'Z');
    CHECK(guard == 'G');
}

TEST(long_reply_does_not_leak_into_next) {
    fake::Instrument inst;
    inst.respond = [](const std::string& cmd) -> std::optional<std::string> {
        if (cmd == "BIG?") return std::string(3000, 'x');
        return std::string("small");
    };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    static char big[kTextSize];
    CHECK(waitResult(*e, h, e->query(h, "BIG?"), big, sizeof big) == kDone);
    CHECK(std::strlen(big) == kTextSize - 1);
    char out[16] = "";
    CHECK(waitResult(*e, h, e->query(h, "SMALL?"), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "small") == 0);
}

TEST(unknown_job_is_minus_4) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    char out[8];
    CHECK(e->result(h, 9999, out, sizeof out) == kErrUnknownJob);
    CHECK(e->result(h, 0, out, sizeof out) == kErrUnknownJob);
}

TEST(queue_full_is_minus_3) {
    fake::Instrument inst = echoInstrument();
    inst.replyDelayMs = 200;
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    bool sawFull = false;
    int accepted = 0;
    for (int i = 0; i < kMaxJobs + 8; ++i) {
        const int32_t r = e->query(h, "PING?");
        if (r == kErrQueueFull) sawFull = true;
        if (r > 0) ++accepted;
    }
    CHECK(sawFull);
    CHECK(accepted <= kMaxJobs + 1);
    char text[64] = "";
    CHECK(e->lastError(h, text, sizeof text) == kErrQueueFull);
    CHECK(std::strstr(text, "queue") != nullptr);
    e->closeAll(0);
}

TEST(watch_table_full_is_minus_3) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    for (int i = 0; i < kMaxWatches; ++i) CHECK(e->watch(h, "PING?", 1000) == i + 1);
    CHECK(e->watch(h, "PING?", 1000) == kErrQueueFull);
    char text[64] = "";
    CHECK(e->lastError(h, text, sizeof text) == kErrQueueFull);
    CHECK(std::strstr(text, "watch") != nullptr);
}

TEST(late_reply_is_not_taken_for_the_next_reply) {
    fake::Instrument inst = echoInstrument();
    inst.replyDelayMs = 150;
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "timeout=100");
    CHECK(waitFor([&] { return e->state(h) == 1; }));
    char out[64] = "";
    CHECK(waitResult(*e, h, e->query(h, "A?"), out, sizeof out) == kErrTimeout);
    fake::setReplyDelay(0);  // the answer to A? still arrives, 50 ms too late
    CHECK(waitResult(*e, h, e->query(h, "B?"), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "REPLY:B?") == 0);
}

TEST(stale_input_is_dropped_before_a_query) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    CHECK(waitFor([&] { return e->state(h) == 1; }));
    fake::push("NOISE");
    char out[64] = "";
    CHECK(waitResult(*e, h, e->query(h, "B?"), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "REPLY:B?") == 0);
}

TEST(close_sends_queued_writes_but_not_queries) {
    fake::Instrument inst = echoInstrument();
    inst.replyDelayMs = 200;
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    CHECK(waitFor([&] { return e->state(h) == 1; }));
    CHECK(e->query(h, "BUSY?") > 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(e->query(h, "SKIPPED?") > 0);
    CHECK(e->write(h, "RUN 0") > 0);
    CHECK(e->closeAll(2000) == 1);
    const auto w = fake::writes();
    CHECK(std::find(w.begin(), w.end(), std::string("RUN 0\n")) != w.end());
    CHECK(std::find(w.begin(), w.end(), std::string("SKIPPED?\n")) == w.end());
}

TEST(job_queued_before_a_failed_open_reports_the_error) {
    fake::Instrument inst = echoInstrument();
    inst.failOpen = true;
    auto e = makeEngine(inst);
    fake::holdOpen(true);
    const int32_t h = e->open(kSocket, "");
    const int32_t job = e->query(h, "X?");
    fake::holdOpen(false);
    CHECK(job > 0);
    CHECK(waitFor([&] { return e->state(h) == kErrVisa; }));
    char out[16] = "";
    CHECK(e->result(h, job, out, sizeof out) == kErrVisa);
}

TEST(readterm_none_reply_ends_at_timeout) {
    fake::Instrument inst = echoInstrument();
    inst.endIndicator = false;
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "readterm=none;timeout=100");
    char out[32] = "";
    CHECK(waitResult(*e, h, e->query(h, "X?"), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "REPLY:X?") == 0);
}

TEST(watch_updates_sequence_and_age) {
    fake::Instrument inst;
    auto counter = std::make_shared<std::atomic<int>>(20);
    inst.respond = [counter](const std::string&) -> std::optional<std::string> {
        return std::to_string(counter->fetch_add(1)) + ".0";
    };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    const int32_t w = e->watch(h, "TEMP?", 30);
    CHECK(w >= 1 && w <= kMaxWatches);
    char out[32] = "";
    int32_t first = 0;
    CHECK(waitFor([&] { return (first = e->watchRead(h, w, out, sizeof out)) > 0; }));
    int32_t later = 0;
    CHECK(waitFor([&] { return (later = e->watchRead(h, w, out, sizeof out)) > first; }));
    CHECK(std::strstr(out, ".0") != nullptr);
    const int32_t age = e->watchAge(h, w);
    CHECK(age >= 0 && age < 1000);
}

TEST(watch_reports_error_then_recovers) {
    fake::Instrument inst;
    auto calls = std::make_shared<std::atomic<int>>(0);
    inst.respond = [calls](const std::string&) -> std::optional<std::string> {
        if (calls->fetch_add(1) < 3) return std::nullopt;
        return std::string("OK");
    };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "timeout=50");
    const int32_t w = e->watch(h, "TEMP?", 10);
    char out[32] = "";
    CHECK(waitFor([&] { return e->watchRead(h, w, out, sizeof out) == kErrTimeout; }));
    CHECK(waitFor([&] { return e->watchRead(h, w, out, sizeof out) > 0; }));
    CHECK(std::strcmp(out, "OK") == 0);
}

TEST(watch_age_before_first_reading) {
    fake::Instrument inst;
    inst.replyDelayMs = 300;
    inst.respond = [](const std::string&) -> std::optional<std::string> { return std::string("1"); };
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    const int32_t w = e->watch(h, "TEMP?", 1000);
    char out[8] = "";
    CHECK(e->watchRead(h, w, out, sizeof out) == 0);
    CHECK(e->watchAge(h, w) == kErrNotReady);
    CHECK(e->watchRead(h, 0, out, sizeof out) == kErrBadArg);
    CHECK(e->watchRead(h, kMaxWatches, out, sizeof out) == kErrBadArg);
    e->closeAll(0);
}

TEST(serial_options_only_for_asrl) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open("ASRL3::INSTR", "baud=19200;parity=even;timeout=750");
    CHECK(waitFor([&] { return e->state(h) == 1; }));
    CHECK(fake::attr(VI_ATTR_ASRL_BAUD) == 19200);
    CHECK(fake::attr(VI_ATTR_ASRL_PARITY) == 2);
    CHECK(fake::attr(VI_ATTR_ASRL_DATA_BITS) == 8);
    CHECK(fake::attr(VI_ATTR_ASRL_STOP_BITS) == 10);
    CHECK(fake::hasAttr(VI_ATTR_ASRL_END_OUT) && fake::attr(VI_ATTR_ASRL_END_OUT) == VI_ASRL_END_NONE);
    CHECK(fake::attr(VI_ATTR_ASRL_END_IN) == VI_ASRL_END_TERMCHAR);
    CHECK(fake::attr(VI_ATTR_TERMCHAR) == '\n');
    CHECK(fake::attr(VI_ATTR_TERMCHAR_EN) == VI_TRUE);
    CHECK(fake::attr(VI_ATTR_TMO_VALUE) == 750);

    const int32_t h2 = e->open(kSocket, "baud=19200");
    CHECK(waitFor([&] { return e->state(h2) == 1; }));
    CHECK(!fake::hasAttr(VI_ATTR_ASRL_BAUD));
    CHECK(fake::attr(VI_ATTR_TERMCHAR_EN) == VI_TRUE);
}

TEST(readterm_none_disables_termchar) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open("ASRL1::INSTR", "readterm=none");
    CHECK(waitFor([&] { return e->state(h) == 1; }));
    CHECK(fake::attr(VI_ATTR_TERMCHAR_EN) == VI_FALSE);
    CHECK(fake::attr(VI_ATTR_ASRL_END_IN) == VI_ASRL_END_NONE);
}

TEST(missing_visa_reports_minus_7) {
    auto e = makeEngine(echoInstrument(), fake::missingProvider);
    const int32_t h = e->open(kSocket, "");
    CHECK(h >= 1);
    CHECK(waitFor([&] { return e->state(h) != 0; }));
    CHECK(e->state(h) == kErrNoVisa);
    char err[256] = "";
    CHECK(e->lastError(h, err, sizeof err) == kErrNoVisa);
    CHECK(std::strstr(err, "not installed") != nullptr);
    CHECK(e->write(h, "X") == kErrNotReady);
}

TEST(open_failure_reports_visa_error) {
    fake::Instrument inst = echoInstrument();
    inst.failOpen = true;
    auto e = makeEngine(inst);
    const int32_t h = e->open("ASRL9::INSTR", "");
    CHECK(waitFor([&] { return e->state(h) != 0; }));
    CHECK(e->state(h) == kErrVisa);
    char err[256] = "";
    e->lastError(h, err, sizeof err);
    CHECK(std::strstr(err, "fake status") != nullptr);
}

TEST(bad_arguments_rejected) {
    auto e = makeEngine(echoInstrument());
    CHECK(e->open(kSocket, "bogus=1") == kErrBadArg);
    char err[256] = "";
    CHECK(e->lastError(0, err, sizeof err) == kErrBadArg);
    CHECK(std::strstr(err, "bogus") != nullptr);
    CHECK(e->open(nullptr, "") == kErrBadArg);
    CHECK(e->open("", "") == kErrBadArg);
    const int32_t h = e->open(kSocket, "");
    CHECK(e->write(h, nullptr) == kErrBadArg);
    CHECK(e->watch(h, "TEMP?", 0) == kErrBadArg);
    std::string tooLong(kTextSize + 10, 'a');
    CHECK(e->query(h, tooLong.c_str()) == kErrBadArg);
}

TEST(bad_handle_and_closed) {
    auto e = makeEngine(echoInstrument());
    CHECK(e->state(0) == kErrBadHandle);
    CHECK(e->state(kMaxSessions + 1) == kErrBadHandle);
    CHECK(e->write(5, "X") == kErrBadHandle);
    const int32_t h = e->open(kSocket, "");
    CHECK(e->close(h) == 0);
    CHECK(e->write(h, "X") == kErrClosed);
    CHECK(e->state(h) == kErrClosed);
    e->closeAll(1000);
    CHECK(e->query(h, "X?") == kErrClosed);
    CHECK(e->close(h) == 0);
}

TEST(close_during_slow_query) {
    fake::Instrument inst = echoInstrument();
    inst.replyDelayMs = 400;
    auto e = makeEngine(inst);
    const int32_t h = e->open(kSocket, "");
    e->query(h, "PING?");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    auto t0 = Clock::now();
    CHECK(e->close(h) == 0);
    CHECK(Clock::now() - t0 < std::chrono::milliseconds(50));
    t0 = Clock::now();
    CHECK(e->closeAll(2000) == 0);  // already closed by close(h); closeAll still waits for its worker
    CHECK(Clock::now() - t0 < std::chrono::milliseconds(1500));
    CHECK(fake::openSessions() == 0);
    const int32_t h2 = e->open(kSocket, "");
    CHECK(h2 >= 1);
    CHECK(waitFor([&] { return e->state(h2) == 1; }));
}

TEST(no_free_session_is_minus_8) {
    auto e = makeEngine(echoInstrument());
    for (int i = 0; i < kMaxSessions; ++i) CHECK(e->open(kSocket, "") >= 1);
    CHECK(e->open(kSocket, "") == kErrNoSession);
    CHECK(e->closeAll(2000) == kMaxSessions);
}

TEST(read_job_reads_without_write) {
    auto e = makeEngine(echoInstrument());
    const int32_t h = e->open(kSocket, "");
    CHECK(waitFor([&] { return e->state(h) == 1; }));
    fake::push("EVENT 1");
    char out[32] = "";
    CHECK(waitResult(*e, h, e->read(h), out, sizeof out) == kDone);
    CHECK(std::strcmp(out, "EVENT 1") == 0);
    CHECK(fake::writes().empty());
}
