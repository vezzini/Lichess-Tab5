// Tests for src/power/battery: pack voltage to charge left.
#include "power/battery.h"
#include <stdio.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

int main(void)
{
    CHECK(battery_percent_from_mv(8300) == 100);        /* full */
    CHECK(battery_percent_from_mv(8230) == 97 || battery_percent_from_mv(8230) == 98);
    CHECK(battery_percent_from_mv(7400) == 40);         /* nominal: 3.7 V a cell */
    CHECK(battery_percent_from_mv(6000) == 0);          /* the Tab5 shuts down */
    CHECK(battery_percent_from_mv(5800) == 0);
    CHECK(battery_percent_from_mv(0) == -1);            /* no battery */
    CHECK(battery_percent_from_mv(3900) == -1);
    CHECK(battery_percent_from_mv(12000) == -1);
    int prev = -1;                                      /* never goes down as voltage rises */
    for (int mv = 6000; mv <= 8400; mv += 10) {
        int p = battery_percent_from_mv(mv);
        CHECK(p >= prev && p >= 0 && p <= 100);
        prev = p;
    }
    if (g_failures) { printf("%d failure(s)\n", g_failures); return 1; }
    printf("battery: all tests passed\n");
    return 0;
}
