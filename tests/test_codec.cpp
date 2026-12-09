// Tests for engine/codec: the JSON form of packed values.
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

#include "../engine/codec/json.hpp"

using namespace goblocks;
using namespace goblocks::codec;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static Packed num(double d) { return Packed{d}; }
static Packed str(std::string s) { return Packed{std::move(s)}; }

static bool throws(const std::string& text) {
    try {
        from_json(text);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

int main() {
    // Plain values, and numbers that need care.
    CHECK(to_json(Packed{}) == "null");
    CHECK(to_json(Packed{true}) == "true");
    CHECK(to_json(num(1)) == "1");
    CHECK(to_json(num(0.1)) == "0.1");
    CHECK(to_json(num(-0.0)) == "-0");
    CHECK(to_json(num(INFINITY)) == "inf");
    CHECK(to_json(num(-INFINITY)) == "-inf");
    CHECK(to_json(num(NAN)) == "nan");
    CHECK(std::get<double>(from_json("0.1").data) == 0.1);
    CHECK(std::signbit(std::get<double>(from_json("-0").data)));
    CHECK(std::isnan(std::get<double>(from_json("nan").data)));
    CHECK(std::get<double>(from_json("-inf").data) == -INFINITY);
    CHECK(std::get<double>(from_json("1e300").data) == 1e300);

    // Strings come back byte for byte, control bytes and invalid UTF-8 too.
    std::string bytes("a\"b\\c\n\t\x01\0\xff\xc3\xa9", 12);
    CHECK(std::get<std::string>(from_json(to_json(str(bytes))).data) == bytes);
    CHECK(to_json(str(std::string("\0", 1))) == "\"\\u0000\"");
    // Escapes other writers use, including a surrogate pair.
    CHECK(std::get<std::string>(from_json(R"("\u00e9\/\ud83d\ude00")").data) == "\xc3\xa9/\xf0\x9f\x98\x80");
    CHECK(throws(R"("\ud83d")"));

    // Tables: an empty one is an array, an array part wins over fields.
    PackedTable empty;
    CHECK(to_json(Packed{empty}) == "[]");
    PackedTable arr;
    arr.array = {num(1), Packed{}, str("x")};
    CHECK(to_json(Packed{arr}) == "[1,null,\"x\"]");
    PackedTable obj;
    obj.fields = {{"a", num(1)}, {"b", Packed{arr}}};
    std::string text = to_json(Packed{obj});
    CHECK(text == "{\"a\":1,\"b\":[1,null,\"x\"]}");
    Packed back = from_json(" { \"a\" : 1 , \"b\" : [ 1 , null , \"x\" ] } ");
    CHECK(to_json(back) == text);

    // Datatypes cannot be written; bad and too-deep text is refused.
    bool refused = false;
    try {
        to_json(Packed{Value{Vector3{1, 2, 3}}});
    } catch (const std::runtime_error&) {
        refused = true;
    }
    CHECK(refused);
    CHECK(throws("[1,"));
    CHECK(throws("{\"a\" 1}"));
    CHECK(throws("1 2"));
    CHECK(throws("tru"));
    CHECK(throws(std::string(kMaxDepth + 2, '[') + std::string(kMaxDepth + 2, ']')));
    CHECK(!throws(std::string(kMaxDepth, '[') + std::string(kMaxDepth, ']')));

    if (failures) {
        std::fprintf(stderr, "%d codec check(s) failed\n", failures);
        return 1;
    }
    std::puts("codec: all checks passed");
    return 0;
}
