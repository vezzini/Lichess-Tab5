// Firmware implementation of hal/audio.h: the sounds (made in code, see
// src/audio/sound_synth) through the ES8388 and the speaker, from a task of
// their own so the screen never waits for them.
#include "hal/audio.h"
#include "audio/sound_synth.h"
#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "hal_audio";

#define RATE 48000
#define MAX_SAMPLES (RATE)         /* 1 s: longer than any sound */

static esp_codec_dev_handle_t s_spk;
static QueueHandle_t s_queue;
static int16_t *s_buf;
static volatile int s_volume = 80;

static void audio_task(void *arg)
{
    (void)arg;
    hal_sound_t snd;
    for (;;) {
        if (xQueueReceive(s_queue, &snd, portMAX_DELAY) != pdTRUE) continue;
        int n = sound_synth(snd, s_buf, MAX_SAMPLES, RATE);
        if (n > 0 && s_volume > 0) esp_codec_dev_write(s_spk, s_buf, n * (int)sizeof(int16_t));
    }
}

void hal_audio_init(void)
{
    if (s_spk) return;
    s_spk = bsp_audio_codec_speaker_init();
    if (!s_spk) {
        ESP_LOGE(TAG, "no speaker: sounds are off");
        return;
    }
    esp_codec_dev_sample_info_t fs = {
        .bits_per_sample = 16,
        .channel = 1,
        .sample_rate = RATE,
    };
    s_buf = heap_caps_malloc(MAX_SAMPLES * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_queue = xQueueCreate(4, sizeof(hal_sound_t));
    if (!s_buf || !s_queue || esp_codec_dev_open(s_spk, &fs) != ESP_CODEC_DEV_OK ||
        xTaskCreate(audio_task, "audio", 4096, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the sounds");
        s_spk = NULL;
        return;
    }
    esp_codec_dev_set_out_vol(s_spk, s_volume);
    ESP_LOGI(TAG, "speaker ready");
}

void hal_audio_play(hal_sound_t snd)
{
    if (!s_spk || s_volume <= 0) return;
    xQueueSend(s_queue, &snd, 0);   /* a full queue drops it: never wait */
}

void hal_audio_set_volume(int percent)
{
    s_volume = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (s_spk) esp_codec_dev_set_out_vol(s_spk, s_volume);
}
