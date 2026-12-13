// test_markers.cpp - guards the two rules a teammate dot depends on.
//
// Both are the kind of thing that fails silently. If isLocalPlayerActor() is
// wrong in one direction the player gets a dot pinned to their own arrow at
// 0 m; wrong in the other, every teammate disappears. Neither shows up as a
// crash, and neither shows up in a screenshot of an empty single-player disc -
// which is why this is a test and not a note.
#include <cstdint>
#include <cstdio>
#include <string>

#include "game/markers.h"
#include "ui/bearing.h"

namespace {

int g_failures = 0;

void check(const char* what, bool ok) {
    if (ok) {
        return;
    }
    std::printf("FAIL %s\n", what);
    ++g_failures;
}

}  // namespace

int main() {
    // The enum grew to four kinds when teammates were added. A stale
    // kMarkerKindCount is not cosmetic: the disc uses it to size per-kind
    // tables, so a count that is too small drops the newest kind silently.
    check("four marker kinds", sn2mm::kMarkerKindCount == 4);

    // --- "is this actor me?" -------------------------------------------------
    // The only correct answer is by identity. A teammate is an
    // ASN2PlayerCharacter exactly like the local pawn, so nothing about the
    // class distinguishes them.
    {
        int localPawn = 0;
        int teammate = 1;

        check("the local pawn is the local player",
              sn2mm::isLocalPlayerActor(&localPawn, &localPawn));
        check("a teammate is not the local player",
              !sn2mm::isLocalPlayerActor(&teammate, &localPawn));
        // Before the pawn is known (first frame, or a broken read) nothing may
        // be excluded: dropping actors on a null pawn would erase every
        // teammate, and drawing one extra dot on the player is the lesser bug.
        check("an unknown pawn excludes nobody",
              !sn2mm::isLocalPlayerActor(&localPawn, nullptr));
        check("a null actor is never the player",
              !sn2mm::isLocalPlayerActor(nullptr, &localPawn));
        check("a null actor with a null pawn",
              !sn2mm::isLocalPlayerActor(nullptr, nullptr));
    }

    // --- the name the strip prints ------------------------------------------
    // drawBearing() prints markerKindName() verbatim. A kind without a case
    // falls through to "marker", which would make a teammate read as an
    // anonymous dot on the map's status line.
    // The panel is in Chinese now, so these are the strings the strip prints.
    check("teammate is named",
          std::string(sn2mm::markerKindName(sn2mm::MarkerKind::Teammate)) == "队友");
    check("beacon is still named",
          std::string(sn2mm::markerKindName(sn2mm::MarkerKind::Beacon)) == "信标");
    check("vehicle is still named",
          std::string(sn2mm::markerKindName(sn2mm::MarkerKind::Vehicle)) == "载具");
    check("base is still named",
          std::string(sn2mm::markerKindName(sn2mm::MarkerKind::Base)) == "基地");
    // The fallback has to survive a kind from a newer build, so it is checked
    // with a value the enum does not define.
    check("an unknown kind falls back",
          std::string(sn2mm::markerKindName(static_cast<sn2mm::MarkerKind>(99))) == "marker");

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("all marker checks passed\n");
    return 0;
}
