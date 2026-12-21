// The simulator keeps the sounds and the brightness asked for (for tests).
#pragma once
#include "hal/audio.h"

/** Sounds played so far (with sound on); *last gets the latest. */
int hal_audio_sim_played(hal_sound_t *last);
int hal_audio_sim_volume(void);

/** The last brightness set (the sim has no backlight). */
int hal_display_sim_brightness(void);

/** How often the app asked the sim to switch off (it cannot). */
int hal_power_sim_offs(void);
int hal_ota_sim_restarts(void);       /* hal_ota_restart calls */
