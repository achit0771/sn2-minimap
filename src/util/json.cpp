// json.cpp - the flat-object reader behind json.h.
//
// The parser is a single pass over the buffer with a hand-rolled scanner. It
// never allocates, never recurses, and never moves backwards, which is what
// makes it safe to run on a stack buffer inside the render detour.
//
// Numbers go through strtod. That is technically locale-sensitive (a locale with
// a comma decimal separator would stop at the '.'), but the C runtime in this
// process is never put into such a locale and the game itself is compiled with
// the default "C" locale, so the risk is theoretical. It is noted here rather
// than "fixed" with a hand-written float parser, which would be a larger and
// more bug-prone thing than the problem it solves.
#include "util/json.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace sn2mm {
namespace {

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

// 0-15 for one hex digit, 0xFF for anything else. Used only by the colour
// literal scanner, which must reject "0x" or a stray 'G' rather than stopping
// early and silently accepting a shorter colour than the author wrote.
unsigned nibbleOfText(char c) {
    if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<unsigned>(c - 'A' + 10);
    return 0xFFu;
}

// Length of a UTF-8 sequence that starts with `lead`, so a multi-byte character
// inside a string is skipped as one unit instead of being mistaken for
// punctuation. Returns 0 for a UTF-8 continuation byte, which is never a valid
// lead and therefore an error in a well-formed file.
int utf8Length(unsigned char lead) {
    if (lead < 0x80) return 1;
    if ((lead & 0xE0) == 0xC0) return 2;
    if ((lead & 0xF0) == 0xE0) return 3;
    if ((lead & 0xF8) == 0xF0) return 4;
    return 0;
}

}  // namespace

bool JsonObject::fail(int line, const char* what) {
    std::snprintf(error_, sizeof(error_), "line %d: %s", line, what);
    return false;
}

bool JsonObject::parse(const char* text, std::size_t length) {
    count_ = 0;
    error_[0] = '\0';

    std::size_t i = 0;
    int line = 1;

    // Skips whitespace and both comment forms. Returns false only when a block
    // comment is left unterminated - an unterminated comment is indistinguishable
    // from a truncated file, and silently accepting it would swallow everything
    // after it.
    auto skipTrivia = [&](bool& ok) {
        ok = true;
        while (i < length) {
            const char c = text[i];
            if (isSpace(c)) {
                if (c == '\n') ++line;
                ++i;
                continue;
            }
            if (c == '/' && i + 1 < length && text[i + 1] == '/') {
                while (i < length && text[i] != '\n') ++i;
                continue;
            }
            if (c == '/' && i + 1 < length && text[i + 1] == '*') {
                i += 2;
                bool closed = false;
                while (i + 1 < length) {
                    if (text[i] == '\n') ++line;
                    if (text[i] == '*' && text[i + 1] == '/') {
                        i += 2;
                        closed = true;
                        break;
                    }
                    ++i;
                }
                if (!closed) {
                    ok = fail(line, "unterminated block comment");
                    return;
                }
                continue;
            }
            return;  // significant character
        }
    };

    bool ok = true;
    skipTrivia(ok);
    if (!ok) return false;

    if (i >= length || text[i] != '{') {
        return fail(line, "expected '{' at the start of the file");
    }
    ++i;

    bool first = true;
    for (;;) {
        skipTrivia(ok);
        if (!ok) return false;
        if (i >= length) return fail(line, "unexpected end of file inside the object");

        if (text[i] == '}') {
            ++i;
            break;
        }
        if (!first) {
            if (text[i] != ',') return fail(line, "expected ',' or '}' between entries");
            ++i;
            skipTrivia(ok);
            if (!ok) return false;
            // Trailing comma before the closing brace: legal here on purpose.
            if (i < length && text[i] == '}') {
                ++i;
                break;
            }
        }
        first = false;

        if (i >= length || text[i] != '"') return fail(line, "expected a quoted key");
        const int keyLine = line;
        ++i;
        const std::size_t keyStart = i;
        while (i < length && text[i] != '"') {
            const int n = utf8Length(static_cast<unsigned char>(text[i]));
            if (n == 0) return fail(line, "invalid UTF-8 in a key");
            if (text[i] == '\n') return fail(line, "unterminated key");
            i += static_cast<std::size_t>(n);
        }
        if (i >= length) return fail(keyLine, "unterminated key");
        const std::size_t keyLength = i - keyStart;
        ++i;

        if (count_ >= kCapacity) return fail(line, "too many keys");
        Entry& entry = entries_[count_];
        if (keyLength >= sizeof(entry.key)) return fail(keyLine, "key too long");
        std::memcpy(entry.key, text + keyStart, keyLength);
        entry.key[keyLength] = '\0';
        entry.value = JsonValue{};

        skipTrivia(ok);
        if (!ok) return false;
        if (i >= length || text[i] != ':') return fail(line, "expected ':' after a key");
        ++i;
        skipTrivia(ok);
        if (!ok) return false;
        if (i >= length) return fail(line, "missing value");

        const char c = text[i];
        if (c == '"') {
            ++i;
            const std::size_t valueStart = i;
            while (i < length && text[i] != '"') {
                const int n = utf8Length(static_cast<unsigned char>(text[i]));
                if (n == 0) return fail(line, "invalid UTF-8 in a string");
                if (text[i] == '\n') return fail(line, "unterminated string");
                i += static_cast<std::size_t>(n);
            }
            if (i >= length) return fail(line, "unterminated string");
            const std::size_t valueLength = i - valueStart;
            ++i;
            if (valueLength >= sizeof(entry.value.text)) return fail(line, "string value too long");
            std::memcpy(entry.value.text, text + valueStart, valueLength);
            entry.value.text[valueLength] = '\0';
            entry.value.type = JsonType::String;
        } else if (c == '#') {
            // A bare #RRGGBBAA colour literal. This is what the settings writer
            // emits for every colour key, so without this branch the file the
            // mod writes for itself cannot be read back: the template would
            // parse as "unsupported value" on the next launch and every colour
            // the user edited would silently revert to the compiled-in default.
            //
            // Stored as a String, exactly as if it had been quoted, because
            // that is what the colour readers expect. Only the eight hex digits
            // and an optional '#RRGGBB' form are accepted; anything else is a
            // typo worth reporting rather than guessing at.
            const std::size_t start = i;
            while (i < length && i - start < 9) {
                const char d = text[i];
                if (i == start) {
                    if (d != '#') break;
                } else if (nibbleOfText(d) == 0xFFu) {
                    break;
                }
                ++i;
            }
            const std::size_t digits = i - start - 1;
            if (digits != 6 && digits != 8) {
                return fail(line, "hex colour must be 6 or 8 digits after '#'");
            }
            entry.value.type = JsonType::String;
            std::memcpy(entry.value.text, text + start, i - start);
            entry.value.text[i - start] = '\0';
        } else if (c == 't' && length - i >= 4 && std::memcmp(text + i, "true", 4) == 0) {
            i += 4;
            entry.value.type = JsonType::Bool;
            entry.value.boolean = true;
        } else if (c == 'f' && length - i >= 5 && std::memcmp(text + i, "false", 5) == 0) {
            i += 5;
            entry.value.type = JsonType::Bool;
            entry.value.boolean = false;
        } else if (c == '-' || c == '+' || isDigit(c) || c == '.') {
            // strtod needs a NUL-terminated buffer, and the input is not one.
            // The scan is bounded by `length`, and the number itself is copied
            // into a small local so no out-of-bounds read is possible even when
            // the number sits at the very end of the buffer.
            char scratch[64];
            std::size_t n = 0;
            while (i < length && n + 1 < sizeof(scratch)) {
                const char d = text[i];
                const bool numeric = isDigit(d) || d == '-' || d == '+' || d == '.' || d == 'e' ||
                                     d == 'E';
                if (!numeric) break;
                scratch[n++] = d;
                ++i;
            }
            scratch[n] = '\0';
            if (n == 0) return fail(line, "invalid number");
            // If the buffer was too small to hold the whole number, the digits
            // that follow are still number characters; refuse rather than parse a
            // truncated prefix as if it were the value.
            if (i < length) {
                const char d = text[i];
                const bool numeric = isDigit(d) || d == '-' || d == '+' || d == '.' || d == 'e' ||
                                     d == 'E';
                if (numeric) return fail(line, "number too long");
            }
            char* end = nullptr;
            const double parsed = std::strtod(scratch, &end);
            if (end == scratch || *end != '\0') return fail(line, "malformed number");
            entry.value.type = JsonType::Number;
            entry.value.number = parsed;
        } else if (c == 'n' && length - i >= 4 && std::memcmp(text + i, "null", 4) == 0) {
            // null is accepted and left as Missing: a key set to null is the
            // hand-edited way of saying "use the default", which is exactly what
            // a Missing key means.
            i += 4;
            entry.value.type = JsonType::Missing;
        } else {
            return fail(line, "unsupported value (expected a number, boolean, string or null)");
        }

        ++count_;
    }

    skipTrivia(ok);
    if (!ok) return false;
    // Trailing content after the closing brace is an error: it is almost always
    // a second stray object left behind by a copy-paste, and silently ignoring
    // it would make half the file take effect and look like a mysterious bug.
    if (i < length) return fail(line, "unexpected text after the closing '}'");

    return true;
}

const JsonValue* JsonObject::find(const char* key) const {
    for (int k = 0; k < count_; ++k) {
        if (std::strcmp(entries_[k].key, key) == 0) {
            return &entries_[k].value;
        }
    }
    return nullptr;
}

const char* JsonObject::keyAt(int index) const {
    if (index < 0 || index >= count_) return nullptr;
    return entries_[index].key;
}

const JsonValue* JsonObject::valueAt(int index) const {
    if (index < 0 || index >= count_) return nullptr;
    return &entries_[index].value;
}

void appendNumber(char* out, std::size_t capacity, double value) {
    // %.10g keeps 0.85 as "0.85" and 220 as "220" rather than emitting a wall of
    // trailing zeroes that makes the file look machine-generated.
    std::snprintf(out, capacity, "%.10g", value);
}

void appendBool(char* out, std::size_t capacity, bool value) {
    std::snprintf(out, capacity, "%s", value ? "true" : "false");
}

}  // namespace sn2mm
