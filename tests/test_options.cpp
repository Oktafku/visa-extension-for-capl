#include <clocale>
#include <cstring>

#include "core/fields.h"
#include "core/options.h"
#include "test.h"

using vx::parseField;
using vx::parseOptions;
using vx::SessionOptions;

TEST(options_defaults_on_empty) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("", o, err, sizeof err));
    CHECK(o.baud == 9600);
    CHECK(o.dataBits == 8);
    CHECK(o.parity == 0);
    CHECK(o.stopBits == 10);
    CHECK(o.flow == 0);
    CHECK(o.termLen == 1 && o.term[0] == '\n');
    CHECK(o.readTerm == '\n');
    CHECK(o.timeoutMs == 2000);
}

TEST(options_null_is_defaults) {
    SessionOptions o;
    o.baud = 1;
    char err[128] = "";
    CHECK(parseOptions(nullptr, o, err, sizeof err));
    CHECK(o.baud == 9600);
}

TEST(options_serial_settings) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("baud=115200;databits=7;parity=even;stopbits=2;flow=rtscts", o, err, sizeof err));
    CHECK(o.baud == 115200);
    CHECK(o.dataBits == 7);
    CHECK(o.parity == 2);
    CHECK(o.stopBits == 20);
    CHECK(o.flow == 2);
}

TEST(options_stopbits_one_and_a_half) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("stopbits=1.5;flow=xonxoff;parity=odd", o, err, sizeof err));
    CHECK(o.stopBits == 15);
    CHECK(o.flow == 1);
    CHECK(o.parity == 1);
}

TEST(options_crlf_terminator) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("term=CRLF", o, err, sizeof err));
    CHECK(o.termLen == 2 && o.term[0] == '\r' && o.term[1] == '\n');
    CHECK(o.readTerm == '\n');
}

TEST(options_hex_terminators) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("term=0x02;readterm=0x03", o, err, sizeof err));
    CHECK(o.termLen == 1 && o.term[0] == 0x02);
    CHECK(o.readTerm == 0x03);
}

TEST(options_term_none_defaults_readterm_lf) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("term=none", o, err, sizeof err));
    CHECK(o.termLen == 0);
    CHECK(o.readTerm == '\n');
}

TEST(options_readterm_none) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("readterm=none", o, err, sizeof err));
    CHECK(o.readTerm == -1);
}

TEST(options_timeout) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions("timeout=500", o, err, sizeof err));
    CHECK(o.timeoutMs == 500);
}

TEST(options_case_and_spaces) {
    SessionOptions o;
    char err[128] = "";
    CHECK(parseOptions(" Baud = 19200 ; PARITY=Odd ; term=cr ;", o, err, sizeof err));
    CHECK(o.baud == 19200);
    CHECK(o.parity == 1);
    CHECK(o.termLen == 1 && o.term[0] == '\r');
    CHECK(o.readTerm == '\r');
}

TEST(options_unknown_key_fails) {
    SessionOptions o;
    char err[128] = "";
    CHECK(!parseOptions("bogus=1", o, err, sizeof err));
    CHECK(std::strstr(err, "bogus") != nullptr);
}

TEST(options_bad_number_fails) {
    SessionOptions o;
    char err[128] = "";
    CHECK(!parseOptions("baud=abc", o, err, sizeof err));
    CHECK(std::strstr(err, "baud") != nullptr);
}

TEST(options_bad_choice_fails) {
    SessionOptions o;
    char err[128] = "";
    CHECK(!parseOptions("parity=sometimes", o, err, sizeof err));
    CHECK(!parseOptions("term=0xZZ", o, err, sizeof err));
    CHECK(!parseOptions("databits=9", o, err, sizeof err));
    CHECK(!parseOptions("baud", o, err, sizeof err));
}

TEST(field_comma_separated) {
    double v = 0;
    CHECK(parseField("25.4,85.0", 1, &v));
    CHECK(v == 85.0);
}

TEST(field_space_separated_negative) {
    double v = 0;
    CHECK(parseField("OK 12 -3.5", 2, &v));
    CHECK(v == -3.5);
}

TEST(field_mixed_separators) {
    double v = 0;
    CHECK(parseField("1.0; 2.0 ,3.0\r\n", 2, &v));
    CHECK(v == 3.0);
}

TEST(field_plus_sign_and_exponent) {
    double v = 0;
    CHECK(parseField("+1.5e2", 0, &v));
    CHECK(v == 150.0);
}

TEST(field_not_a_number) {
    double v = 0;
    CHECK(!parseField("a,b", 0, &v));
    CHECK(!parseField("12abc", 0, &v));
}

TEST(field_index_out_of_range) {
    double v = 0;
    CHECK(!parseField("1,2", 2, &v));
    CHECK(!parseField("1,2", -1, &v));
    CHECK(!parseField("", 0, &v));
}

TEST(field_null_safe) {
    double v = 0;
    CHECK(!parseField(nullptr, 0, &v));
    CHECK(!parseField("1", 0, nullptr));
}

TEST(field_parse_ignores_locale) {
    // A decimal-comma locale must not change how replies are parsed.
    // Linux and Windows spell the locale differently; the CI images may have only one of them.
    const char* names[] = {"de_DE.UTF-8", "de_DE", "German_Germany.1252", "de-DE"};
    for (const char* name : names)
        if (std::setlocale(LC_ALL, name) != nullptr) break;
    double v = 0;
    CHECK(parseField("1.5", 0, &v));
    CHECK(v == 1.5);
    std::setlocale(LC_ALL, "C");
}
