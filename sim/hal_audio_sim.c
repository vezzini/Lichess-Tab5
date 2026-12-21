// HAL: sound effects and the backlight in the simulator: no sound, no
// backlight, only what was asked for (for tests).
#include "hal_audio_sim.h"
#include "audio/sound_synth.h"
#include "hal/display_input.h"

static int s_played, s_volume = 80;
static hal_sound_t s_last;

void hal_audio_init(void) {}

void hal_audio_play(hal_sound_t snd)
{
    if (s_volume <= 0 || sound_synth_len(snd, 48000) == 0) return;
    s_played++;
    s_last = snd;
}

void hal_audio_set_volume(int percent) { s_volume = percent < 0 ? 0 : percent > 100 ? 100 : percent; }

int hal_audio_sim_played(hal_sound_t *last)
{
    if (last) *last = s_last;
    return s_played;
}

int hal_audio_sim_volume(void) { return s_volume; }

/* The sim has no backlight: the level is only kept (for tests). */
static int s_brightness = 100;
void hal_display_set_brightness(int percent) { s_brightness = percent; }
int hal_display_sim_brightness(void) { return s_brightness; }
