// Shared by the headless LVGL tests: a 1280x720 display without a window, a
// fake clock and a scripted virtual finger that drives the real LVGL input
// path (pressed / pressing / released / clicked). Include once per test
// program (everything here is static).
#pragma once
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>

static int g_failures;
#define CHECK(cond) do { if (!(cond)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); g_failures++; } } while (0)

static uint32_t g_ms;
static inline uint32_t harness_tick_cb(void) { return g_ms; }

static lv_point_t g_pt;
static bool g_pressed;
static inline void harness_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point = g_pt;
    data->state = g_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static inline void harness_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    (void)area; (void)px;
    lv_display_flush_ready(disp);
}

/* Advance the fake clock by `ms`, running LVGL every 10 ms. */
static inline void run(int ms)
{
    for (int t = 0; t < ms; t += 10) {
        g_ms += 10;
        lv_timer_handler();
    }
}

static inline void harness_init(void)
{
    lv_init();
    lv_tick_set_cb(harness_tick_cb);

    lv_display_t *disp = lv_display_create(1280, 720);
    static uint8_t buf[1280 * 72 * 2];
    lv_display_set_buffers(disp, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, harness_flush_cb);

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, harness_read_cb);
}

static inline void tap_point(lv_point_t p)
{
    g_pt = p;
    run(50);
    g_pressed = true;
    run(80);
    g_pressed = false;
    run(80);
}

/* Press at a, slide to b in six steps, release. */
static inline void drag_points(lv_point_t a, lv_point_t b)
{
    g_pt = a;
    run(50);
    g_pressed = true;
    run(60);
    for (int i = 1; i <= 6; i++) {
        g_pt.x = a.x + (b.x - a.x) * i / 6;
        g_pt.y = a.y + (b.y - a.y) * i / 6;
        run(40);
    }
    g_pressed = false;
    run(80);
}

/* Tap the centre of an object (a button, say) as a finger would. */
static inline void tap_obj(lv_obj_t *obj)
{
    lv_area_t a;
    lv_obj_update_layout(obj);                  /* a box that has just opened: lay it out first */
    lv_obj_get_coords(obj, &a);
    lv_point_t p = { (a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2 };
    tap_point(p);
}

/* With <env_var>=<dir> set, write the screen to <dir>/<name>.ppm for review.
 * The top layer (message boxes, a dragged piece) is blended on top. */
static inline void shot(const char *env_var, const char *name)
{
    const char *dir = getenv(env_var);
    if (!dir) return;
    lv_draw_buf_t *buf = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    if (!buf) return;
    lv_draw_buf_t *top = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%u %u\n255\n", (unsigned)buf->header.w, (unsigned)buf->header.h);
        for (uint32_t y = 0; y < buf->header.h; y++) {
            const uint8_t *row = buf->data + y * buf->header.stride;
            const uint8_t *trow = top && y < top->header.h ? top->data + y * top->header.stride : NULL;
            for (uint32_t x = 0; x < buf->header.w; x++) {
                uint8_t px[3] = { row[x * 3 + 2], row[x * 3 + 1], row[x * 3] };
                if (trow && x < top->header.w) {      /* ARGB8888 is B, G, R, A in memory */
                    const uint8_t *t = trow + x * 4;
                    for (int c = 0; c < 3; c++)
                        px[c] = (uint8_t)((t[2 - c] * t[3] + px[c] * (255 - t[3])) / 255);
                }
                fwrite(px, 1, 3, f);
            }
        }
        fclose(f);
    }
    if (top) lv_draw_buf_destroy(top);
    lv_draw_buf_destroy(buf);
}
