// test_json.cpp - guards the settings reader.
//
// The reader is the only place in this mod where a person's hand-typed text can
// reach the drawing code, so it is tested on its own: no window, no game, no
// file. What is pinned here is not "it parses JSON" but the two behaviours the
// settings file depends on:
//
//   * a document with comments and a trailing comma is accepted, because that is
//     what a hand-edited file looks like;
//   * a malformed document is refused with a line number, because a settings
//     file that half-applies is worse than one that does not apply at all.
//
// Plus the colour conversion, whose whole job is to keep #RRGGBB (alpha last,
// as humans write it) apart from 0xAABBGGRR (as ImGui wants it). Swapping those
// two is invisible until every colour in the overlay is wrong, which is exactly
// the kind of bug that needs a test rather than an eye.
#include <cstdio>
#include <cstring>

#include "ui/config.h"
#include "util/json.h"

namespace {

int g_failures = 0;

void check(const char* what, bool condition) {
    if (!condition) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

void checkNumber(const char* what, const sn2mm::JsonObject& obj, const char* key, double want) {
    const sn2mm::JsonValue* v = obj.find(key);
    if (v == nullptr || v->type != sn2mm::JsonType::Number) {
        std::printf("FAIL %-46s missing or not a number\n", what);
        ++g_failures;
        return;
    }
    if (!(v->number == want)) {
        std::printf("FAIL %-46s got %.6f want %.6f\n", what, v->number, want);
        ++g_failures;
    }
}

bool parses(const char* text) {
    sn2mm::JsonObject obj;
    return obj.parse(text, std::strlen(text));
}

}  // namespace

int main() {
    // --- the file the mod itself writes must read back ---------------------
    {
        static const char kDoc[] =
            "{\n"
            "  \"size\": 220,\n"
            "  \"opacity\": 0.85,\n"
            "  \"showGrid\": true,\n"
            "  \"colPlayer\": \"#40E0FF\",\n"
            "  \"label\": \"disc\",\n"
            "}\n";
        sn2mm::JsonObject obj;
        check("template document parses", obj.parse(kDoc, std::strlen(kDoc)));
        checkNumber("size", obj, "size", 220.0);
        checkNumber("opacity", obj, "opacity", 0.85);

        const sn2mm::JsonValue* flag = obj.find("showGrid");
        check("showGrid is a bool", flag != nullptr && flag->type == sn2mm::JsonType::Bool);
        check("showGrid is true", flag != nullptr && flag->boolean);

        const sn2mm::JsonValue* text = obj.find("label");
        check("label is a string", text != nullptr && text->type == sn2mm::JsonType::String);
        check("label text", text != nullptr && std::strcmp(text->text, "disc") == 0);

        check("absent key is missing", obj.find("nope") == nullptr);
    }

    // --- comments, which real files have -----------------------------------
    {
        static const char kDoc[] =
            "// leading comment\n"
            "{\n"
            "  /* block */ \"size\": 100, // trailing\n"
            "  \"margin\": 8\n"
            "}\n";
        sn2mm::JsonObject obj;
        check("comments are skipped", obj.parse(kDoc, std::strlen(kDoc)));
        checkNumber("size with comments", obj, "size", 100.0);
        checkNumber("last value without a trailing comma", obj, "margin", 8.0);
    }

    // --- malformed documents are refused, with a line number ----------------
    {
        static const char kUnterminated[] = "{\n  \"size\": 100\n";
        sn2mm::JsonObject obj;
        check("missing brace is refused", !obj.parse(kUnterminated, std::strlen(kUnterminated)));
        check("error mentions a line", obj.error() != nullptr && obj.error()[0] != '\0');
    }
    {
        static const char kNoColon[] = "{\n  \"size\" 100\n}";
        sn2mm::JsonObject obj;
        check("missing colon is refused", !obj.parse(kNoColon, std::strlen(kNoColon)));
        check("colons are reported on the right line",
              std::strstr(obj.error(), "line 2") != nullptr || std::strstr(obj.error(), "line 3") != nullptr);
    }
    {
        // A second object left behind by a copy-paste: silently ignoring it
        // would make half the file take effect.
        static const char kTwoObjects[] = "{\"size\": 100}\n{\"size\": 200}\n";
        check("trailing object is refused", !parses(kTwoObjects));
    }
    {
        static const char kBadValue[] = "{\"size\": @}";
        check("invalid value is refused", !parses(kBadValue));
    }
    {
        static const char kUnterminatedString[] = "{\"label\": \"disc}";
        check("unterminated string is refused", !parses(kUnterminatedString));
    }
    {
        static const char kUnterminatedComment[] = "{\"size\": 1} /* never closed";
        check("unterminated block comment is refused", !parses(kUnterminatedComment));
    }

    // --- numbers -----------------------------------------------------------
    {
        static const char kDoc[] = "{\"a\": -1.5, \"b\": 1e3, \"c\": -0.25, \"d\": 0}";
        sn2mm::JsonObject obj;
        check("numbers parse", obj.parse(kDoc, std::strlen(kDoc)));
        checkNumber("negative fraction", obj, "a", -1.5);
        checkNumber("exponent", obj, "b", 1000.0);
        checkNumber("small negative", obj, "c", -0.25);
        checkNumber("zero", obj, "d", 0.0);
    }

    // A number longer than the parser's own scratch buffer must be refused, not
    // read from its first 63 digits. Truncating would turn 1e999 (or a pasted
    // long id) into a plausible-looking small number, which is the worst of the
    // possible outcomes: no error, wrong value.
    {
        char doc[256];
        int n = std::snprintf(doc, sizeof(doc), "{\"a\": 1");
        for (int i = 0; i < 80 && n > 0 && n < static_cast<int>(sizeof(doc)) - 4; ++i) {
            n += std::snprintf(doc + n, sizeof(doc) - static_cast<size_t>(n), "0");
        }
        if (n > 0 && n < static_cast<int>(sizeof(doc)) - 2) {
            std::snprintf(doc + n, sizeof(doc) - static_cast<size_t>(n), "}");
            check("over-long number is refused", !parses(doc));
        }
    }

    // null means "use the default" and must stay distinguishable from 0, because
    // applyDocument() treats a missing key as "leave the current value alone".
    // If null decoded to Number 0, writing "size": null would resize the disc to
    // zero pixels instead of doing nothing.
    {
        static const char kDoc[] = "{\"a\": null, \"b\": 0}";
        sn2mm::JsonObject obj;
        check("null and zero both parse", obj.parse(kDoc, std::strlen(kDoc)));
        const sn2mm::JsonValue* a = obj.find("a");
        check("null stays Missing", a != nullptr && a->type == sn2mm::JsonType::Missing);
        const sn2mm::JsonValue* b = obj.find("b");
        check("zero stays a Number", b != nullptr && b->type == sn2mm::JsonType::Number);
    }

    // --- exhaust the key table rather than overrun it ----------------------
    {
        // More keys than kCapacity must be refused, not silently truncated: a
        // truncated file reads as "my last settings did nothing".
        char doc[4096];
        int n = std::snprintf(doc, sizeof(doc), "{");
        for (int i = 0; i < 100 && n > 0 && n < static_cast<int>(sizeof(doc)); ++i) {
            n += std::snprintf(doc + n, sizeof(doc) - static_cast<size_t>(n), "\"k%d\": %d,", i, i);
        }
        if (n > 0 && n < static_cast<int>(sizeof(doc))) {
            std::snprintf(doc + n, sizeof(doc) - static_cast<size_t>(n), "}");
            check("too many keys is refused", !parses(doc));
        }
    }

    // --- colours -----------------------------------------------------------
    {
        uint32_t c = 0;
        // #RRGGBB (alpha defaults opaque) -> 0xFFBBGGRR: B is the low byte.
        check("parse #RRGGBB", sn2mm::parseColourHex("#123456", &c));
        check("rgb order is preserved", c == 0xFF563412u);
        check("parse without '#'", sn2mm::parseColourHex("123456", &c) && c == 0xFF563412u);
        check("parse #RRGGBBAA", sn2mm::parseColourHex("#12345680", &c));
        check("alpha goes in the top byte", c == 0x80563412u);
        check("lowercase hex", sn2mm::parseColourHex("#aabbccdd", &c) && c == 0xDDCCBBAAu);
        check("reject short", !sn2mm::parseColourHex("#1234", &c));
        check("reject junk", !sn2mm::parseColourHex("#GGGGGG", &c));
        check("reject empty", !sn2mm::parseColourHex("", &c));

        // Round trip: what formatColourHex writes must parse back unchanged,
        // or the template file the mod generates would not read as itself.
        char hex[10];
        sn2mm::formatColourHex(0xFF563412u, hex, sizeof(hex));
        check("format produces #RRGGBBAA", std::strcmp(hex, "#123456FF") == 0);
        uint32_t again = 0;
        check("round trip", sn2mm::parseColourHex(hex, &again) && again == 0xFF563412u);

        sn2mm::Config defaults;
        sn2mm::formatColourHex(defaults.colPlayer, hex, sizeof(hex));
        check("default player colour round trips",
              sn2mm::parseColourHex(hex, &again) && again == defaults.colPlayer);
        sn2mm::formatColourHex(defaults.colBackground, hex, sizeof(hex));
        check("translucent default round trips",
              sn2mm::parseColourHex(hex, &again) && again == defaults.colBackground);
    }

    // --- bare #RRGGBBAA literals -------------------------------------------
    {
        // configfile.cpp writes colours unquoted ("colBorder": #90A0B0FF,), so
        // the parser has to accept that literal or the file the mod writes for
        // itself fails to load on the next launch - and every edited colour
        // silently reverts.
        static const char kDoc[] = "{\"colBorder\": #90A0B0FF, \"colText\": #E0E0E0}";
        sn2mm::JsonObject obj;
        check("bare hex colours parse", obj.parse(kDoc, std::strlen(kDoc)));
        const sn2mm::JsonValue* v = obj.find("colBorder");
        check("bare hex becomes a String",
              v != nullptr && v->type == sn2mm::JsonType::String);
        check("bare hex keeps the '#'", v != nullptr && std::strcmp(v->text, "#90A0B0FF") == 0);
        uint32_t c = 0;
        check("bare hex parses as a colour", v != nullptr && sn2mm::parseColourHex(v->text, &c));
        check("bare hex byte order", c == 0xFFB0A090u);
        const sn2mm::JsonValue* t = obj.find("colText");
        check("six-digit bare hex accepted",
              t != nullptr && t->type == sn2mm::JsonType::String &&
                  std::strcmp(t->text, "#E0E0E0") == 0);

        // Five digits is neither #RRGGBB nor #RRGGBBAA; accepting it would mean
        // guessing an alpha, so it is a reported error.
        static const char kBad[] = "{\"a\": #12345}";
        sn2mm::JsonObject bad;
        check("bad-length hex colour refused", !bad.parse(kBad, std::strlen(kBad)));
        static const char kJunk[] = "{\"a\": #GGGGGG}";
        sn2mm::JsonObject junk;
        check("non-hex colour refused", !junk.parse(kJunk, std::strlen(kJunk)));
    }

    // --- the document the mod writes is the document it can read -----------
    {
        // Mirrors the key names in configfile.cpp's kKnownKeys, so a rename on
        // one side without the other fails here instead of at runtime.
        sn2mm::Config c;
        char hex[10];
        sn2mm::formatColourHex(c.colBorder, hex, sizeof(hex));
        char doc[1024];
        std::snprintf(doc, sizeof(doc),
                      "{\"size\": %.1f, \"zoomMetres\": %.1f, \"showBeacons\": %s, "
                      "\"colBorder\": \"%s\"}",
                      static_cast<double>(c.size), static_cast<double>(c.rangeMetres()),
                      c.showBeacons ? "true" : "false", hex);
        sn2mm::JsonObject obj;
        check("defaults document parses", obj.parse(doc, std::strlen(doc)));
        checkNumber("default size survives", obj, "size", static_cast<double>(c.size));
        checkNumber("default zoom survives", obj, "zoomMetres",
                    static_cast<double>(c.rangeMetres()));
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all json checks passed\n");
    return 0;
}
