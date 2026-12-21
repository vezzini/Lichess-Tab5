// Pack voltage to charge left, for a 2-cell Li-ion pack.
#include "power/battery.h"

/* Per cell: mV and the charge left at that voltage (resting, light load). */
static const struct { int mv, pct; } CURVE[] = {
    { 3000, 0 }, { 3300, 5 }, { 3500, 12 }, { 3600, 22 }, { 3700, 40 },
    { 3800, 58 }, { 3900, 72 }, { 4000, 85 }, { 4100, 97 }, { 4150, 100 },
};
#define N ((int)(sizeof(CURVE) / sizeof(CURVE[0])))

int battery_percent_from_mv(int mv)
{
    if (mv < 4000 || mv > 9500) return -1;   /* not a 2-cell pack: none fitted */
    int cell = mv / 2;
    if (cell <= CURVE[0].mv) return 0;
    if (cell >= CURVE[N - 1].mv) return 100;
    for (int i = 1; i < N; i++) {
        if (cell <= CURVE[i].mv) {
            int dv = CURVE[i].mv - CURVE[i - 1].mv, dp = CURVE[i].pct - CURVE[i - 1].pct;
            return CURVE[i - 1].pct + (cell - CURVE[i - 1].mv) * dp / dv;
        }
    }
    return 100;
}
