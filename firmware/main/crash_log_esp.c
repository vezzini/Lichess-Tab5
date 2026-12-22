// Crash logging on the Tab5. The last log lines are kept in a ring in RAM
// that a reset leaves alone (.noinit), and a panic adds what went wrong (the
// reason, the program counter, the return address and the task) before the
// chip restarts. At the next start, if it restarted because of a panic, a
// watchdog or a brown-out, all of that is printed over USB and appended to
// crash.log on the storage partition, which keeps the newest 16 KB. There is
// no core dump: that would need a partition of its own, taken from the
// saved games.
#include "crash_log.h"
#include "hal/platform.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_private/panic_internal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "riscv/rvruntime-frames.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "crash";

#define RING_SIZE 3072
#define RING_MAGIC 0x4C4F4721u                  /* the ring holds lines */
#define PANIC_MAGIC 0x50414E21u                 /* a panic was recorded */
#define FILE_NAME "/crash.log"
#define FILE_KEEP (16 * 1024)

typedef struct {
    uint32_t magic;
    uint32_t head;                              /* the next byte to write */
    uint32_t full;                              /* it has wrapped round */
    char text[RING_SIZE];
} log_ring_t;

typedef struct {
    uint32_t magic;
    char reason[64];
    char details[96];                           /* abort()'s message */
    char task[16];
    uint32_t pc, ra, sp, mcause, mtval;
} panic_record_t;

static __NOINIT_ATTR log_ring_t s_ring;
static __NOINIT_ATTR panic_record_t s_panic;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static vprintf_like_t s_vprintf;

static char *s_report;                          /* this start's report, or NULL */
static char s_summary[160];

static void ring_add(const char *s, int n)
{
    portENTER_CRITICAL_SAFE(&s_lock);
    for (int i = 0; i < n; i++) {
        s_ring.text[s_ring.head++] = s[i];
        if (s_ring.head >= RING_SIZE) {
            s_ring.head = 0;
            s_ring.full = 1;
        }
    }
    portEXIT_CRITICAL_SAFE(&s_lock);
}

static int log_vprintf(const char *fmt, va_list args)
{
    char line[200];
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(line, sizeof(line), fmt, copy);
    va_end(copy);
    if (n > 0) ring_add(line, n < (int)sizeof(line) ? n : (int)sizeof(line) - 1);
    return s_vprintf(fmt, args);
}

/* The ring, oldest first, from its first whole line; malloc'd. */
static char *ring_text(void)
{
    if (s_ring.magic != RING_MAGIC || s_ring.head >= RING_SIZE) return NULL;
    size_t n = s_ring.full ? RING_SIZE : s_ring.head;
    char *out = malloc(n + 1);
    if (!out) return NULL;
    if (s_ring.full) {
        memcpy(out, s_ring.text + s_ring.head, RING_SIZE - s_ring.head);
        memcpy(out + RING_SIZE - s_ring.head, s_ring.text, s_ring.head);
    } else {
        memcpy(out, s_ring.text, n);
    }
    out[n] = '\0';
    for (size_t i = 0; i < n; i++)              /* garbage, or bytes that are not text */
        if (out[i] == '\0' || ((unsigned char)out[i] < 32 && out[i] != '\n' && out[i] != '\r' && out[i] != '\033'))
            out[i] = '?';
    if (s_ring.full) {
        char *nl = strchr(out, '\n');
        if (nl) memmove(out, nl + 1, strlen(nl + 1) + 1);
    }
    return out;
}

/* Called by the panic handler (linked with --wrap=esp_panic_handler): note
 * what happened, then go on to the usual handler, which prints and restarts. */
void __real_esp_panic_handler(panic_info_t *info);
void __wrap_esp_panic_handler(panic_info_t *info)
{
    memset(&s_panic, 0, sizeof(s_panic));
    /* abort() stops the CPU with an illegal instruction: name the abort
     * instead, with its message, which says where it was called. */
    snprintf(s_panic.reason, sizeof(s_panic.reason), "%s",
             g_panic_abort ? "abort()" : info->reason ? info->reason : "?");
    if (g_panic_abort && g_panic_abort_details)
        snprintf(s_panic.details, sizeof(s_panic.details), "%s", g_panic_abort_details);
    const RvExcFrame *f = info->frame;
    if (f) {
        s_panic.pc = f->mepc;
        s_panic.ra = f->ra;
        s_panic.sp = f->sp;
        s_panic.mcause = f->mcause;
        s_panic.mtval = f->mtval;
    } else {
        s_panic.pc = (uint32_t)(uintptr_t)info->addr;
    }
    TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(info->core);
    snprintf(s_panic.task, sizeof(s_panic.task), "%s", t ? pcTaskGetName(t) : "-");
    s_panic.magic = PANIC_MAGIC;
    __real_esp_panic_handler(info);
}

static const char *reset_name(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_PANIC: return "a panic";
    case ESP_RST_INT_WDT: return "the interrupt watchdog";
    case ESP_RST_TASK_WDT: return "the task watchdog";
    case ESP_RST_WDT: return "a watchdog";
    case ESP_RST_BROWNOUT: return "a brown-out (the supply dropped)";
    case ESP_RST_CPU_LOCKUP: return "a CPU lock-up";
    default: return NULL;
    }
}

void crash_log_init(void)
{
    esp_reset_reason_t reason = esp_reset_reason();
    const char *why = reset_name(reason);
    // A short press of the Tab5's power button resets the chip with a core-watchdog code (0x7), so the plain
    // ESP_RST_WDT is no crash on its own. Still counted: the interrupt watchdog (it restarts through the panic
    // handler with its own reason) and any noted panic. Left out with it: a hang so early in a start that only
    // the bootloader's 9 s watchdog catches it. The task watchdog only warns in the log and never restarts.
    if (reason == ESP_RST_WDT && s_panic.magic != PANIC_MAGIC) {
        ESP_LOGI(TAG, "Started after a watchdog reset, as the power button gives; not logged as a crash.");
        why = NULL;
    }
    if (why) {
        const esp_app_desc_t *app = esp_app_get_description();
        char sha[9];
        esp_app_get_elf_sha256(sha, sizeof(sha));
        char *lines = ring_text();
        bool panic = s_panic.magic == PANIC_MAGIC;
        size_t len = 512 + (lines ? strlen(lines) : 0);
        s_report = malloc(len);
        if (s_report) {
            int n = snprintf(s_report, len, "=== The last start ended in %s. App %s, ELF %s.\n", why,
                             app->version, sha);
            if (panic)
                n += snprintf(s_report + n, len - n,
                              "Panic: %s%s%s\nTask %s, PC 0x%08lx, RA 0x%08lx, SP 0x%08lx, MCAUSE 0x%08lx, "
                              "MTVAL 0x%08lx\n",
                              s_panic.reason, s_panic.details[0] ? ": " : "", s_panic.details, s_panic.task,
                              (unsigned long)s_panic.pc, (unsigned long)s_panic.ra, (unsigned long)s_panic.sp,
                              (unsigned long)s_panic.mcause, (unsigned long)s_panic.mtval);
            snprintf(s_report + n, len - n, "The last log lines before it:\n%s=== end\n",
                     lines ? lines : "(none kept)\n");
        }
        free(lines);
        if (panic && s_panic.details[0])
            snprintf(s_summary, sizeof(s_summary), "It restarted after a panic in task %s: %s.", s_panic.task,
                     s_panic.details);
        else if (panic)
            snprintf(s_summary, sizeof(s_summary), "It restarted after a panic (%s) in task %s, at 0x%08lx.",
                     s_panic.reason, s_panic.task, (unsigned long)s_panic.pc);
        else
            snprintf(s_summary, sizeof(s_summary), "It restarted because of %s.", why);
    }
    memset(&s_panic, 0, sizeof(s_panic));
    s_ring.magic = RING_MAGIC;
    s_ring.head = s_ring.full = 0;
    s_vprintf = esp_log_set_vprintf(log_vprintf);
}

void crash_log_save(const char *root)
{
    if (!s_report) return;
    printf("\n%s\n", s_report);                 /* over USB: straight, not through the ring */
    if (!root) return;
    char path[64];
    snprintf(path, sizeof(path), "%s" FILE_NAME, root);
    /* Keep the newest: what is there (its last FILE_KEEP bytes less this
     * report, from a whole line), then this report. */
    size_t rlen = strlen(s_report), keep = rlen < FILE_KEEP ? FILE_KEEP - rlen : 0;
    char *old = NULL;
    size_t olen = 0;
    FILE *f = fopen(path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        if (size > 0 && keep) {
            olen = (size_t)size < keep ? (size_t)size : keep;
            old = malloc(olen);
            fseek(f, size - (long)olen, SEEK_SET);
            if (old && fread(old, 1, olen, f) != olen) olen = 0;
        }
        fclose(f);
    }
    size_t from = 0;
    if (old && olen == keep) {                  /* it was cut: start at a whole line */
        while (from < olen && old[from] != '\n') from++;
        if (from < olen) from++;
    }
    f = fopen(path, "wb");
    if (!f) {
        ESP_LOGE(TAG, "cannot write %s", path);
    } else {
        if (old && olen > from) fwrite(old + from, 1, olen - from, f);
        fwrite(s_report, 1, rlen, f);
        fclose(f);
        ESP_LOGW(TAG, "%s Saved in crash.log.", s_summary);
    }
    free(old);
}

bool hal_crash_last(char *out, size_t len)
{
    if (!s_report || !len) return false;
    snprintf(out, len, "%s", s_summary);
    return true;
}
