// Use synthetic heights with the real ring walk, cache, retry and publication.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "game/terrain.h"

namespace sn2mm {
namespace {

int scans = 0;
int queries = 0;
bool ready = false;
double missingFromX = 1e20;
double missingThroughX = -1e20;
bool unstreamedRing = false;
int redundant = 0;
double validBeforeX = -1e20;
bool haveProxies = true;
float height = -10000.0f;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}

}  // namespace

struct TerrainTest {
    static void start(TerrainSampler& sampler) { sampler.ready_ = true; }
};

bool TerrainSampler::discoverLandscapes(void*, const FVector&, bool) {
    ++scans;
    return haveProxies;
}

float TerrainSampler::sampleWorld(double x, double y) {
    ++queries;
    if (x < validBeforeX) ++redundant;
    if (unstreamedRing && std::max(std::abs(x - 400), std::abs(y - 400)) == 4000)
        return std::nanf("");
    return ready && x < missingFromX && x > missingThroughX ? height : std::nanf("");
}

// Same disc geometry as the reported 400 px minimap at heading zero.
int coverage(const TerrainSampler& terrain, const FVector& player, int metres) {
    const auto view = terrain.snapshot();
    int filled = 0;
    for (int i = -99; i < 100; i += 2) {
        for (int j = -99; j < 100; j += 2) {
            if (i * i + j * j <= 10000 &&
                std::isfinite(terrainHeightAt(view, player.X + i * metres, player.Y + j * metres))) {
                ++filled;
            }
        }
    }
    return filled;
}

void testPartial() {
    static TerrainSampler sampler;
    TerrainTest::start(sampler);
    int world = 3;
    FVector player{400, 400, -10000};
    ready = true;
    height = -25000;
    missingFromX = 8000;
    for (int t = 0; t < 5000; t += 10) sampler.tick(&world, player, t);
    const int partial = coverage(sampler, player, 150);
    check(partial > 0 && partial < 7860, "a partially streamed disc has holes");
    check(sampler.heightAtWorld(400, 400) == height, "centre starts valid");
    check(std::isnan(sampler.heightAtWorld(12400, 400)), "no invented heights");
    validBeforeX = missingFromX;
    missingFromX = 1e20;
    for (int t = 5000; t < 10000; t += 10) sampler.tick(&world, player, t);
    const int filled = coverage(sampler, player, 150);
    std::printf("150 m stationary: %d -> %d / 7860\n", partial, filled);
    check(filled == 7860, "late terrain fills without movement or a missing centre");
    check(redundant == 0, "repair preserves existing valid heights");
    check(std::isnan(sampler.heightAtWorld(32400, 400)), "off-disc miss waits for wider zoom");
    for (int metres : {250, 400}) {
        const int initial = coverage(sampler, player, metres);
        const int t0 = metres * 100;
        const int prev = queries;
        sampler.tick(&world, player, t0, metres);
        check(queries > prev && queries - prev <= 256, "zoom starts a bounded repair immediately");
        for (int t = t0 + 10; t < t0 + 3000; t += 10) sampler.tick(&world, player, t, metres);
        const int n = coverage(sampler, player, metres);
        std::printf("%d m zoom: %d -> %d / 7860\n", metres, initial, n);
        check(initial < 7860 && n == 7860, "zoom recovers all visible heights");
    }
    check(redundant == 0, "zoom never clears known terrain");
    validBeforeX = -1e20;
    const int idle = scans;
    for (int t = 43000; t < 50000; t += 10) sampler.tick(&world, player, t, 400);
    check(scans == idle, "complete 400 m coverage stays idle");
}

void testStreamingEdges() {
    static TerrainSampler sampler;
    TerrainTest::start(sampler);
    int world = 4, empty = 5, moving = 6;
    FVector player{400, 400, -5000};
    unstreamedRing = true;
    for (int t = 0; t < 6000; t += 10) sampler.tick(&world, player, t, 400);
    check(std::isnan(sampler.heightAtWorld(4400, 400)), "empty ring stays blank");
    check(sampler.heightAtWorld(32400, 400) == height, "empty ring does not hide outer terrain");
    const int start = scans;
    for (int t = 6000; t < 11000; t += 10) sampler.tick(&world, player, t, 400);
    check(scans - start <= 10, "persistent ring gaps back off");
    unstreamedRing = false;
    for (int t = 11000; t < 14000; t += 10) sampler.tick(&world, player, t, 400);
    check(sampler.heightAtWorld(4400, 400) == height, "late ring recovered");
    missingThroughX = 8000;
    for (int t = 14000; t < 20000; t += 10) sampler.tick(&empty, player, t, 250);
    check(std::isnan(sampler.heightAtWorld(400, 400)), "centre can stay empty");
    check(sampler.heightAtWorld(16400, 400) == height, "recover a sector with an empty centre");

    missingThroughX = -1e20;
    missingFromX = 8000;
    for (int t = 20000; t < 24000; t += 10) sampler.tick(&moving, player, t, 400);
    const int initial = coverage(sampler, player, 400);
    const int activeScans = scans;
    for (int t = 24000; t < 26000; t += 10) sampler.tick(&moving, player, t, 400);
    check(scans - activeScans <= 22, "long run of missing heights backs off");
    missingFromX = 1e20;
    for (int t = 26000; t < 33000; t += 10) {
        player.X += 10;  // 10 m/s across cached misses
        sampler.tick(&moving, player, t, 400);
    }
    const int n = coverage(sampler, player, 400);
    std::printf("400 m moving: %d -> %d / 7860\n", initial, n);
    check(initial < 7860 && n == 7860, "continuous movement still repairs the disc");

    // At 80 m only the inner part of the missing area should be touched.
    player.X = -159600;
    missingFromX = player.X + 4000;
    for (int t = 33000; t < 37000; t += 10) sampler.tick(&world, player, t, 80);
    const int near = coverage(sampler, player, 80);
    missingFromX = 1e20;
    for (int t = 37000; t < 41000; t += 10) sampler.tick(&world, player, t, 80);
    const int after = coverage(sampler, player, 80);
    std::printf("80 m stationary: %d -> %d / 7860\n", near, after);
    check(near < 7860 && after == 7860, "small radius recovers at negative world coordinates");
    check(std::isnan(sampler.heightAtWorld(player.X + 24000, player.Y)), "small zoom stays local");
}

}  // namespace sn2mm

int main() {
    using namespace sn2mm;
    static TerrainSampler terrain;
    TerrainTest::start(terrain);
    int world = 1;
    int other = 2;
    FVector player{-211470.0, 428140.0, -13490.0};
    const auto here = [&] { return terrain.heightAtWorld(player.X, player.Y); };
    for (int t = 10000; t < 15000; t += 10) terrain.tick(&world, player, t);
    check(std::isnan(here()), "empty landscape must not become sea level");
    check(scans <= 6 && queries <= 15, "stationary misses do not rescan every tick");
    std::printf("empty terrain: %d scans, %d samples in 500 ticks\n", scans, queries);

    ready = true;
    for (int t = 15000; t < 17000; t += 10) terrain.tick(&world, player, t);
    std::printf("restored centre %.6f, expected %.6f, scans %d, samples %d, seq %llu\n",
                here(), height, scans, queries, static_cast<unsigned long long>(terrain.snapshot().sequence));
    // Bilinear interpolation accumulates float error. Tolerance is in cm.
    check(std::fabs(here() - height) < 0.01f, "stationary centre recovers");
    check(std::fabs(terrain.heightAtWorld(player.X + 32000, player.Y) - height) < 0.01f, "outer rings catch up");
    const int before = scans;
    const auto seq = terrain.snapshot().sequence;
    for (int t = 17000; t < 27000; t += 10) terrain.tick(&world, player, t);
    check(scans == before, "no idle actor traversal once filled");
    check(terrain.snapshot().sequence == seq, "no idle grid republication");
    std::puts("filled terrain: 0 extra scans in 1000 stationary ticks");

    player.X += 64000.0;
    terrain.tick(&world, player, 27000);
    check(scans > before && std::fabs(here() - height) < 0.01f, "movement revalidates proxies and refills");
    haveProxies = false;
    terrain.tick(&other, player, 27010);
    check(std::isnan(here()), "world change drops old samples");
    const int noProxyScans = scans;
    for (int t = 27020; t < 27260; t += 10) terrain.tick(&other, player, t);
    check(scans == noProxyScans, "missing proxies back off while streaming");
    haveProxies = true;
    height = 0.0f;
    for (int t = 27260; t < 29000; t += 10) terrain.tick(&other, player, t);
    check(here() == 0.0f, "real zero height is preserved");
    testPartial();
    testStreamingEdges();
    std::puts("terrain_streaming: all checks passed");
}
