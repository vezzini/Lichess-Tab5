// Tests for src/audio/sound_synth: every sound is there, short, within the
// level limit, not silent, and the same each time; and the sim's audio HAL.
#include "audio/sound_synth.h"
#include "hal_audio_sim.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

#define RATE 48000

static void test_sounds(void)
{
    static int16_t a[RATE], b[RATE];
    for (int s = HAL_SND_MOVE; s <= HAL_SND_GAME_END; s++) {
        int len = sound_synth_len((hal_sound_t)s, RATE);
        CHECK(len > RATE / 50 && len < RATE);              /* 20 ms .. 1 s */
        CHECK(sound_synth((hal_sound_t)s, a, RATE, RATE) == len);
        CHECK(sound_synth((hal_sound_t)s, b, RATE, RATE) == len);
        CHECK(memcmp(a, b, (size_t)len * sizeof(int16_t)) == 0);
        int peak = 0;
        for (int i = 0; i < len; i++) if (abs(a[i]) > peak) peak = abs(a[i]);
        CHECK(peak > 3000);                                 /* audible */
        CHECK(peak <= (int)(0.6 * 32767) + 1);
        CHECK(abs(a[0]) < 500 && abs(a[len - 1]) < 500);    /* no click at the ends */
        /* A short buffer gets the start only. */
        CHECK(sound_synth((hal_sound_t)s, b, 100, RATE) == 100);
        CHECK(memcmp(a, b, 100 * sizeof(int16_t)) == 0);
    }
    /* Longer for the end of a game than for a move. */
    CHECK(sound_synth_len(HAL_SND_GAME_END, RATE) > 4 * sound_synth_len(HAL_SND_MOVE, RATE));
    CHECK(sound_synth_len((hal_sound_t)99, RATE) == 0);
    CHECK(sound_synth((hal_sound_t)99, a, RATE, RATE) == 0);
    CHECK(sound_synth(HAL_SND_MOVE, a, RATE, 0) == 0);
}

static void test_sim_hal(void)
{
    hal_sound_t last;
    int n = hal_audio_sim_played(NULL);
    hal_audio_play(HAL_SND_CHECK);
    CHECK(hal_audio_sim_played(&last) == n + 1 && last == HAL_SND_CHECK);
    hal_audio_set_volume(0);                                /* off: nothing plays */
    hal_audio_play(HAL_SND_MOVE);
    CHECK(hal_audio_sim_played(&last) == n + 1 && last == HAL_SND_CHECK);
    hal_audio_set_volume(150);
    CHECK(hal_audio_sim_volume() == 100);
    hal_audio_play(HAL_SND_MOVE);
    CHECK(hal_audio_sim_played(&last) == n + 2 && last == HAL_SND_MOVE);
}

int main(void)
{
    test_sounds();
    test_sim_hal();
    if (g_failures) { printf("%d failure(s)\n", g_failures); return 1; }
    printf("sound: all tests passed\n");
    return 0;
}
