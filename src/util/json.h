// json.h - just enough JSON to read a hand-edited settings file.
//
// Not a general JSON library, and deliberately so. The settings file is a flat
// object of numbers and booleans written by a human; every feature a real parser
// would add (nesting, arrays, escapes beyond the trivial, arbitrary precision)
// is a feature that could be wrong in a way that silently reinterprets somebody's
// config. This one accepts a flat object of scalars, rejects everything else
// loudly, and allocates nothing.
//
// Two deliberate departures from RFC 8259, both because the file is hand-edited:
//
//   * `//` line comments and `/* */` block comments are skipped,
//   * a trailing comma before `}` is accepted.
//
// Both are extensions that only ever help a person typing the file, and neither
// can change the meaning of a document that is already valid JSON.
#pragma once

#include <cstddef>

namespace sn2mm {

enum class JsonType { Missing, Bool, Number, String };

struct JsonValue {
    JsonType type = JsonType::Missing;
    bool boolean = false;
    double number = 0.0;
    char text[64] = {0};
};

// A parsed flat object. Fixed capacity, no heap: the settings file has a known
// upper bound on keys, and running out of space is reported rather than grown
// into.
class JsonObject {
public:
    bool parse(const char* text, std::size_t length);

    // nullptr when the key is absent. The returned pointer stays valid until the
    // next parse() on this object.
    const JsonValue* find(const char* key) const;

    // Iteration, for the unknown-key warning. A key that appears in the file but
    // is never read is either a typo or a key removed in a later version, and
    // both are worth saying out loud rather than silently ignoring.
    int count() const { return count_; }
    const char* keyAt(int index) const;
    const JsonValue* valueAt(int index) const;

    // The error, in the form "line 4: expected ':' after a key" - the line is
    // what makes a malformed hand-edited file fixable instead of mysterious.
    const char* error() const { return error_; }

private:
    struct Entry {
        char key[48];
        JsonValue value;
    };

    static constexpr int kCapacity = 64;

    Entry entries_[kCapacity];
    int count_ = 0;
    char error_[128] = {0};

    bool fail(int line, const char* what);
};

// Writes a value the way parse() reads it. Used to emit the template file, so
// the template cannot drift from the reader.
void appendNumber(char* out, std::size_t capacity, double value);
void appendBool(char* out, std::size_t capacity, bool value);

}  // namespace sn2mm
