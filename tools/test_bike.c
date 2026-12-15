/* test_bike.c - the motorbike's boost and wheelie, checked on a PC.  gcc -I fieldtest/include tools/test_bike.c -o t && ./t
   The brief: the boost goes faster for a short time, EASES IN FAST and EASES OUT SLOWLY; a wheelie button. */
#include <stdio.h>
#include <math.h>
#include "bikephys.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { checks++; } } while (0)
static int checks;

int main(void) {
    BikePhys b; bikeReset(&b);
    /* cruise at full throttle */
    for (int i = 0; i < 120; i++) bikeStep(&b, 1, 0, 0, 1);
    CHECK(fabsf(b.spd - BIKE_SPEED) < 1e-4f, "cruise speed %.4f != %.4f", b.spd, BIKE_SPEED);

    /* boost: X on the first frame */
    CHECK(bikeBoostStart(&b) == 1, "boost did not start");
    CHECK(bikeBoostStart(&b) == 0, "a second X while burning must do nothing");
    const float peakCap = BIKE_SPEED * (1.0f + BIKE_BOOST_EXTRA);
    float spd[400]; int n = 0; float peak = 0; int peakAt = 0, in90 = -1, burnEnd = -1;
    for (int f = 0; f < 400; f++) {
        bikeStep(&b, 1, 0, 0, 1);
        spd[n++] = b.spd;
        if (b.spd > peak) { peak = b.spd; peakAt = f; }
        if (in90 < 0 && b.spd >= BIKE_SPEED + 0.9f * (peakCap - BIKE_SPEED)) in90 = f + 1;
        if (burnEnd < 0 && b.boostT == 0) burnEnd = f;
    }
    const float extra = peakCap - BIKE_SPEED;
    printf("boost: cruise %.3f -> peak %.3f (cap %.3f) at frame %d; 90%% of the gain after %d frames; burn ends at frame %d\n", BIKE_SPEED, peak, peakCap, peakAt, in90, burnEnd);
    CHECK(peak > BIKE_SPEED * 1.6f && peak <= peakCap + 1e-4f, "peak %.4f not in (1.6x, cap]", peak);
    CHECK(in90 > 0 && in90 <= 8, "ease-in too slow: 90%% of the gain took %d frames (want <= 8)", in90);
    /* ease out: frames from the end of the burn until the gain has fallen to 50% / 10% */
    int out50 = -1, out10 = -1;
    for (int f = burnEnd; f < 400; f++) {
        const float g = (spd[f] - BIKE_SPEED) / extra;
        if (out50 < 0 && g <= 0.5f) out50 = f - burnEnd;
        if (out10 < 0 && g <= 0.1f) out10 = f - burnEnd;
    }
    printf("ease out: gain halves after %d frames, is down to 10%% after %d frames (the ease-in took %d)\n", out50, out10, in90);
    CHECK(out50 >= 25, "ease-out too abrupt: half the gain gone after %d frames (want >= 25)", out50);
    CHECK(out10 >= 60, "ease-out too abrupt: 90%% gone after %d frames (want >= 60)", out10);
    CHECK(out50 >= 4 * in90, "ease-out (%d) is not much slower than ease-in (%d)", out50, in90);
    /* monotone: the speed never rises after the burn ends, and never falls during the rise */
    int bad = 0;
    for (int f = 1; f <= peakAt; f++) if (spd[f] + 1e-6f < spd[f - 1]) bad++;
    for (int f = burnEnd + 1; f < 400; f++) if (spd[f] > spd[f - 1] + 1e-6f) bad++;
    CHECK(bad == 0, "speed envelope is not monotone (%d reversals)", bad);
    /* the gain is smooth: no frame changes speed by more than the thrust allows */
    float maxStep = 0; for (int f = 1; f < 400; f++) { float d = fabsf(spd[f] - spd[f - 1]); if (d > maxStep) maxStep = d; }
    printf("largest speed change in one frame: %.4f\n", maxStep);
    CHECK(maxStep < 0.04f, "a jerk of %.4f in one frame", maxStep);

    /* cooldown */
    bikeReset(&b); for (int i = 0; i < 120; i++) bikeStep(&b, 1, 0, 0, 1);
    bikeBoostStart(&b);
    for (int i = 0; i < BIKE_BOOST_FRAMES; i++) bikeStep(&b, 1, 0, 0, 1);
    CHECK(b.boostT == 0 && b.boostCool == BIKE_BOOST_COOL, "after the burn: boostT %d cool %d", b.boostT, b.boostCool);
    CHECK(bikeBoostStart(&b) == 0, "boost restarted during the cooldown");
    for (int i = 0; i < BIKE_BOOST_COOL; i++) bikeStep(&b, 1, 0, 0, 1);
    CHECK(bikeBoostStart(&b) == 1, "boost not ready after the cooldown");

    /* a boost with the throttle released still thrusts forward, and braking beats it */
    bikeReset(&b); bikeBoostStart(&b);
    for (int i = 0; i < 20; i++) bikeStep(&b, 0, 0, 0, 1);
    CHECK(b.spd > BIKE_SPEED, "boost from a standstill with no throttle only reached %.3f", b.spd);
    bikeReset(&b); for (int i = 0; i < 100; i++) bikeStep(&b, 1, 0, 0, 1);
    bikeBoostStart(&b); for (int i = 0; i < 10; i++) bikeStep(&b, 1, 1, 0, 1);
    CHECK(b.spd < BIKE_SPEED * 0.9f, "brake did not beat the boost (%.3f)", b.spd);

    /* wheelie */
    bikeReset(&b);
    for (int i = 0; i < 4; i++) bikeStep(&b, 1, 0, 1, 1);
    CHECK(b.pitch == 0, "a wheelie at %.3f speed (below %.3f): pitch %d", b.spd, BIKE_WHEELIE_MIN_SPEED, b.pitch);
    for (int i = 0; i < 100; i++) bikeStep(&b, 1, 0, 0, 1);
    int p10 = 0, p90 = -1;
    for (int f = 0; f < 120; f++) {
        bikeStep(&b, 1, 0, 1, 1);
        if (f == 8) p10 = b.pitch;
        if (p90 < 0 && b.pitch >= 0.9f * BIKE_WHEELIE_MAX) p90 = f + 1;
        CHECK(b.pitch >= 0 && b.pitch <= BIKE_WHEELIE_MAX, "pitch %d out of range", b.pitch);
    }
    printf("wheelie: pitch %d (max %d, %.0f deg); 90%% after %d frames, %d after 9\n", b.pitch, BIKE_WHEELIE_MAX, BIKE_WHEELIE_MAX * 360.0f / 32768.0f, p90, p10);
    CHECK(b.pitch == BIKE_WHEELIE_MAX, "wheelie never reached the maximum (%d)", b.pitch);
    CHECK(p90 > 6 && p90 < 40, "wheelie rise time %d frames", p90);
    int d10 = -1;
    for (int f = 0; f < 120; f++) { bikeStep(&b, 1, 0, 0, 1); if (d10 < 0 && b.pitch <= BIKE_WHEELIE_MAX / 10) d10 = f + 1; }
    printf("wheelie released: down to 10%% after %d frames, pitch now %d\n", d10, b.pitch);
    CHECK(d10 > 0 && d10 < p90 + 10 && b.pitch == 0, "wheelie did not settle (%d, %d)", d10, b.pitch);
    for (int i = 0; i < 40; i++) bikeStep(&b, 1, 0, 1, 1);
    for (int i = 0; i < 5; i++) bikeStep(&b, 1, 0, 1, 0);          /* in the air: no wheelie */
    int pa = b.pitch; for (int i = 0; i < 60; i++) bikeStep(&b, 1, 0, 1, 0);
    CHECK(pa > 0 && b.pitch == 0, "airborne wheelie must settle (%d -> %d)", pa, b.pitch);
    for (int i = 0; i < 40; i++) bikeStep(&b, 1, 0, 1, 1);
    for (int i = 0; i < 80; i++) bikeStep(&b, 0, 1, 1, 1);          /* brake to a stop while holding Y */
    CHECK(b.pitch == 0 && b.spd == 0.0f, "stopping did not drop the wheelie (%d, %.3f)", b.pitch, b.spd);

    printf("%d checks, %d failures\n", checks, fails);
    return fails != 0;
}
