// The sound effects, made in code: a wooden knock for a move, two for a
// capture, a rising pair of tones for check, three beeps for low time and a
// rising arpeggio for the end of a game.
#include "audio/sound_synth.h"
#include <math.h>

#define PI_F 3.14159265f
#define PEAK 0.6f                  /* of full scale */

typedef struct {
    float start_s, len_s;          /* when it starts, how long it lasts */
    float freq;                    /* Hz; 0 for the noise knock */
    float level;                   /* 0..1 */
    float decay_s;                 /* exponential decay time */
} voice_t;

typedef struct {
    float len_s;
    int n;
    voice_t v[6];
} sound_def_t;

static int def_for(hal_sound_t snd, sound_def_t *d)
{
    static const sound_def_t defs[] = {
        [HAL_SND_MOVE] = { 0.06f, 2, { { 0, 0.06f, 0, 0.8f, 0.007f }, { 0, 0.06f, 190, 0.5f, 0.014f } } },
        [HAL_SND_CAPTURE] = { 0.12f, 4, { { 0, 0.05f, 0, 0.6f, 0.006f }, { 0, 0.05f, 220, 0.35f, 0.012f },
                                          { 0.045f, 0.075f, 0, 0.9f, 0.009f }, { 0.045f, 0.075f, 150, 0.6f, 0.018f } } },
        [HAL_SND_CHECK] = { 0.22f, 3, { { 0, 0.05f, 0, 0.6f, 0.007f }, { 0.02f, 0.08f, 784, 0.45f, 0.06f },
                                        { 0.09f, 0.13f, 1046, 0.5f, 0.07f } } },
        [HAL_SND_LOW_TIME] = { 0.40f, 3, { { 0, 0.07f, 1400, 0.45f, 0.2f }, { 0.13f, 0.07f, 1400, 0.45f, 0.2f },
                                           { 0.26f, 0.07f, 1400, 0.45f, 0.2f } } },
        [HAL_SND_GAME_END] = { 0.75f, 4, { { 0, 0.4f, 523.25f, 0.35f, 0.15f }, { 0.11f, 0.4f, 659.25f, 0.35f, 0.15f },
                                           { 0.22f, 0.4f, 783.99f, 0.35f, 0.15f }, { 0.33f, 0.42f, 1046.5f, 0.4f, 0.18f } } },
    };
    if ((int)snd < 0 || (int)snd >= (int)(sizeof(defs) / sizeof(defs[0])) || defs[snd].n == 0) return 0;
    *d = defs[snd];
    return 1;
}

int sound_synth_len(hal_sound_t snd, int rate)
{
    sound_def_t d;
    if (rate <= 0 || !def_for(snd, &d)) return 0;
    return (int)(d.len_s * (float)rate);
}

int sound_synth(hal_sound_t snd, int16_t *out, int max, int rate)
{
    sound_def_t d;
    if (!out || max <= 0 || rate <= 0 || !def_for(snd, &d)) return 0;
    int n = sound_synth_len(snd, rate);
    if (n > max) n = max;
    uint32_t seed = 0x2545F491u;                 /* fixed: the same knock each time */
    float lp = 0;                                 /* low-passed noise: a duller knock */
    float fade = 0.003f * (float)rate;            /* 3 ms in and out: no clicks */
    for (int i = 0; i < n; i++) {
        float t = (float)i / (float)rate;
        seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
        float noise = (float)(int32_t)seed / 2147483648.0f;
        lp += 0.35f * (noise - lp);
        float s = 0;
        for (int k = 0; k < d.n; k++) {
            const voice_t *v = &d.v[k];
            float u = t - v->start_s;
            if (u < 0 || u >= v->len_s) continue;
            float env = expf(-u / v->decay_s);
            float in = u * (float)rate, out_s = (v->len_s - u) * (float)rate;
            if (in < fade) env *= in / fade;
            if (out_s < fade) env *= out_s / fade;
            float wave = v->freq > 0 ? sinf(2 * PI_F * v->freq * u) : lp * 2.5f;
            s += v->level * env * wave;
        }
        if (s > 1) s = 1;
        if (s < -1) s = -1;
        out[i] = (int16_t)(s * PEAK * 32767.0f);
    }
    return n;
}
