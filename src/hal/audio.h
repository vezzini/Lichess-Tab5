// HAL: sound effects. firmware -> ES8388 ; sim -> SDL audio or no-op
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { HAL_SND_MOVE, HAL_SND_CAPTURE, HAL_SND_CHECK, HAL_SND_LOW_TIME, HAL_SND_GAME_END } hal_sound_t;

void hal_audio_init(void);
void hal_audio_play(hal_sound_t snd);
void hal_audio_set_volume(int percent);

#ifdef __cplusplus
}
#endif
