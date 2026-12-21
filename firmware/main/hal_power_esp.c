// Firmware power side of hal/platform.h on the Tab5 (pins from M5Stack's
// Tab5 docs and their M5Tab5-UserDemo): the IO expander at 0x44 drives the
// IP2326 charger (P5 nCHG_QC_EN, P6 CHG_STAT, P7 CHG_EN) and the power-off
// line (P4 PWROFF_PULSE); an INA226 at 0x41 measures the battery.
#include "hal/platform.h"
#include "power/battery.h"
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_io_expander.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <limits.h>

static const char *TAG = "hal_power";

#define PIN_PWROFF   IO_EXPANDER_PIN_NUM_4
#define PIN_QC_EN_N  IO_EXPANDER_PIN_NUM_5
#define PIN_CHG_STAT IO_EXPANDER_PIN_NUM_6
#define PIN_CHG_EN   IO_EXPANDER_PIN_NUM_7
#define INA226_ADDR  0x41
#define INA226_SHUNT_V 0x01        /* shunt voltage register, 2.5 uV a bit, signed */
#define INA226_BUS_V 0x02          /* bus voltage register, 1.25 mV a bit */
#define CHARGE_SIGN  (-1)          /* the shunt reads negative while the pack charges (measured) */
#define DRAIN_MA     50            /* more than this out of the pack: on battery */
#define READ_EVERY_MS 10000

static esp_io_expander_handle_t s_exp;
static i2c_master_dev_handle_t s_ina;
static int s_percent = -1;
static bool s_external;
static int64_t s_read_at;

static void read_battery(void);

void hal_power_init(void)
{
    s_exp = bsp_io_expander1_init();
    if (s_exp) {
        /* Charging is off until the firmware turns it on (M5Stack's demo does
         * the same at start-up): fast charge allowed, then charging on. */
        /* The driver starts every pin high-impedance with a pull-down: these
         * three have to be driven (push-pull) to reach the charger at all. */
        esp_io_expander_set_dir(s_exp, PIN_PWROFF | PIN_QC_EN_N | PIN_CHG_EN, IO_EXPANDER_OUTPUT);
        esp_io_expander_set_output_mode(s_exp, PIN_PWROFF | PIN_QC_EN_N | PIN_CHG_EN,
                                        IO_EXPANDER_OUTPUT_MODE_PUSH_PULL);
        esp_io_expander_set_level(s_exp, PIN_PWROFF, 0);
        esp_io_expander_set_level(s_exp, PIN_QC_EN_N, 0);
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_io_expander_set_level(s_exp, PIN_CHG_EN, 1);
        esp_io_expander_set_dir(s_exp, PIN_CHG_STAT, IO_EXPANDER_INPUT);
        esp_io_expander_set_pullupdown(s_exp, PIN_CHG_STAT, IO_EXPANDER_PULL_UP);
    } else {
        ESP_LOGE(TAG, "no IO expander: charging stays off");
    }
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = INA226_ADDR,
        .scl_speed_hz = 400000,
    };
    if (!bus || i2c_master_bus_add_device(bus, &cfg, &s_ina) != ESP_OK) {
        ESP_LOGE(TAG, "no battery monitor");
        s_ina = NULL;
    }
    ESP_LOGI(TAG, "charging on");
    read_battery();
}

static int battery_mv(void)
{
    if (!s_ina) return -1;
    uint8_t reg = INA226_BUS_V, v[2];
    if (i2c_master_transmit_receive(s_ina, &reg, 1, v, 2, 100) != ESP_OK) return -1;
    return ((v[0] << 8) | v[1]) * 125 / 100;
}

/* Battery current in mA, positive into the pack (charging): the shunt
 * voltage (2.5 uV a bit) over the 5 mOhm shunt M5Stack's demo calibrates
 * for. INT_MIN if it cannot be read. */
static int battery_ma(void)
{
    if (!s_ina) return INT_MIN;
    uint8_t reg = INA226_SHUNT_V, v[2];
    if (i2c_master_transmit_receive(s_ina, &reg, 1, v, 2, 100) != ESP_OK) return INT_MIN;
    int16_t raw = (int16_t)((v[0] << 8) | v[1]);
    return CHARGE_SIGN * raw / 2;
}

/* Every READ_EVERY_MS: the charge left, and whether the pack is being
 * drained. On battery the Tab5 draws a few hundred mA from it; on USB power
 * the pack charges, or rests once full. */
static void read_battery(void)
{
    int64_t now = esp_timer_get_time() / 1000;
    if (s_read_at != 0 && now - s_read_at < READ_EVERY_MS) return;
    s_read_at = now;
    int mv = battery_mv(), ma = battery_ma();
    s_percent = mv < 0 ? -1 : battery_percent_from_mv(mv);
    s_external = ma != INT_MIN && ma > -DRAIN_MA;
    uint32_t level = 0;
    int stat = s_exp && esp_io_expander_get_level(s_exp, PIN_CHG_STAT, &level) == ESP_OK ? (level & PIN_CHG_STAT) != 0 : -1;
    ESP_LOGI(TAG, "battery %d mV, %d mA, %d%%, CHG_STAT %d: %s", mv, ma, s_percent, stat,
             s_external ? "on USB power" : "on battery");
}

int hal_battery_percent(void)
{
    read_battery();
    return s_percent;
}

bool hal_power_external(void)
{
    read_battery();
    return s_external;
}

bool hal_power_off(void)
{
    s_read_at = 0;                                          /* a fresh reading */
    if (!s_exp || hal_power_external()) return false;      /* on USB it cannot switch off */
    ESP_LOGW(TAG, "switching off");
    for (int i = 0; i < 3; i++) {                           /* as M5Stack's demo: three pulses */
        esp_io_expander_set_level(s_exp, PIN_PWROFF, 1);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_io_expander_set_level(s_exp, PIN_PWROFF, 0);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGW(TAG, "still on after the power-off pulses");
    return false;                                           /* still here: it did not work */
}
