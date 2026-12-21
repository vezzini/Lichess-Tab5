// The sound effects, made in code (no sound files): 16-bit mono PCM.
#pragma once
#include <stdint.h>
#include "hal/audio.h"
#ifdef __cplusplus
extern "C" {
#endif

/** Samples in `snd` at `rate` Hz (0 for an unknown sound). */
int sound_synth_len(hal_sound_t snd, int rate);

/** Write `snd` at `rate` Hz into out (at most `max` samples); returns the
 *  number written. The same sound gives the same samples every time, and
 *  every sample stays within ±60% of full scale. */
int sound_synth(hal_sound_t snd, int16_t *out, int max, int rate);

#ifdef __cplusplus
}
#endif
