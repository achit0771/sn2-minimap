// Use synthetic heights with the real ring walk, cache, retry and publication.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "game/terrain.h"

namespace sn2mm {
namespace {

int scans = 0;
int queries = 0;
bool ready = false;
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

float TerrainSampler::sampleWorld(double, double) {
    ++queries;
    return ready ? height : std::nanf("");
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
    std::puts("terrain_streaming: all checks passed");
}
