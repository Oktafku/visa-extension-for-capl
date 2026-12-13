// A scripted in-memory instrument behind the VisaApi function table, for engine tests.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/visa_api.h"

namespace fake {

struct Instrument {
    // Command (terminator stripped) -> reply (without terminator). nullopt: the instrument stays silent.
    std::function<std::optional<std::string>(const std::string&)> respond;
    int replyDelayMs = 0;
    int dropEvery = 0;     // every Nth command gets no reply
    size_t chunk = 0;      // max bytes per viRead call, 0 = no limit
    bool failOpen = false;
    char replyTerm = '\n';  // appended to every reply
};

void reset(const Instrument& instrument);
void push(const std::string& unsolicited);  // a reply that arrives without a command

const vx::VisaApi* provider(char* err, size_t errSize);
const vx::VisaApi* missingProvider(char* err, size_t errSize);

std::vector<std::string> writes();  // raw bytes of every viWrite, in order
bool hasAttr(vx::ViAttr attr);       // set on the most recently opened session
uint64_t attr(vx::ViAttr attr);
int openSessions();                  // viOpen minus viClose

}  // namespace fake
