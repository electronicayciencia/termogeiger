#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_log.h"

// GY-906 consecutive pins (0..3)
#define PIN_GY906_VCC           GPIO_NUM_0
#define PIN_GY906_GND           GPIO_NUM_1
#define PIN_GY906_SCL           GPIO_NUM_2
#define PIN_GY906_SDA           GPIO_NUM_3

// Piezo push-pull differential pins (5..6) -> 6.6Vpp acoustic snap
#define PIN_PIEZO_A             GPIO_NUM_5
#define PIN_PIEZO_B             GPIO_NUM_6

// Onboard blue LED on ESP32-C3 Super Mini (Active LOW)
#define PIN_ONBOARD_LED         GPIO_NUM_8

// Geiger timing constants (microseconds)
#define TICK_PERIOD_US          200     // 5000 dice rolls/sec (300,000 rolls/min)
#define PIEZO_HALF_CYCLE_US     200     // 200us + 200us = 400us crisp snap (2.5 kHz)
#define GM_DEAD_TIME_US         200     // GM tube recovery blind time after pulse finishes
#define LED_FLASH_US            20000   // 20 ms visual pulse stretcher for the LED

// Sliding window for real-time CPM estimation (10s window)
#define CPM_WINDOW_SEC          10

#define I2C_MASTER_FREQ_HZ      100000
#define MLX90614_ADDR           0x5A
#define MLX90614_REG_TOBJ1      0x07

static const char *TAG = "termogeiger";

typedef struct {
    float temp_c;
    float cpm;
} cal_point_t;

// Calibration lookup table: Body heat = Medium, Scalding (>=60°C) = Critical
static const cal_point_t cpm_lut[] = {
    {  0.0f,     2.0f },  // Freezing -> minimal background
    { 20.0f,    30.0f },  // Room reference -> 30 CPM
    { 26.0f,   120.0f },  // Mild warmth -> ~2 clicks/sec
    { 34.0f,   800.0f },  // Body heat (palm) -> Medium intensity (~13 clicks/sec)
    { 42.0f,  2500.0f },  // Pain threshold -> High warning (~42 clicks/sec)
    { 50.0f,  9000.0f },  // Very hot -> Severe hazard (~150 clicks/sec)
    { 60.0f, 24000.0f },  // Scalding mug / radiator -> Critical (400 clicks/sec)
};

#define LUT_SIZE (sizeof(cpm_lut) / sizeof(cpm_lut[0]))
#define CPM_REF  30.0f

static volatile uint32_t current_threshold = 0; // 16-bit threshold (0..65535)
static volatile int64_t last_pulse_time_us = 0;
static volatile uint32_t total_pulses = 0;

static esp_timer_handle_t led_off_timer;

static esp_err_t mlx90614_read_temp(i2c_master_dev_handle_t dev_handle, uint8_t reg, float *temp_c) {
    uint8_t data[3] = {0};
    esp_err_t err = i2c_master_transmit_receive(dev_handle, &reg, 1, data, 3, 100);
    if (err != ESP_OK) return err;

    uint16_t raw = ((uint16_t)data[1] << 8) | data[0];
    if (raw & 0x8000) return ESP_ERR_INVALID_RESPONSE;

    *temp_c = (raw * 0.02f) - 273.15f;
    return ESP_OK;
}

static float calculate_cpm_lut(float temp) {
    if (temp <= cpm_lut[0].temp_c) return cpm_lut[0].cpm;
    if (temp >= cpm_lut[LUT_SIZE - 1].temp_c) return cpm_lut[LUT_SIZE - 1].cpm;

    for (size_t i = 0; i < LUT_SIZE - 1; i++) {
        if (temp >= cpm_lut[i].temp_c && temp <= cpm_lut[i + 1].temp_c) {
            float ratio = (temp - cpm_lut[i].temp_c) / (cpm_lut[i + 1].temp_c - cpm_lut[i].temp_c);
            return cpm_lut[i].cpm + ratio * (cpm_lut[i + 1].cpm - cpm_lut[i].cpm);
        }
    }
    return CPM_REF;
}

// Converts target CPM into a 16-bit dice threshold (0..65535) for a 200 us tick
static uint32_t cpm_to_threshold(float cpm) {
    // 300,000 ticks per minute at 200 us period
    float ticks_per_min = 60000000.0f / (float)TICK_PERIOD_US;
    float prob = cpm / ticks_per_min;
    if (prob > 1.0f) prob = 1.0f;
    return (uint32_t)(prob * 65535.0f);
}

static void led_off_callback(void *arg) {
    gpio_set_level(PIN_ONBOARD_LED, 1); // Active LOW -> OFF
}

// High-resolution fixed-rate dice roll every 200 us
static void geiger_tick_callback(void *arg) {
    int64_t now = esp_timer_get_time();

    // Ignore rolls while piezo is firing (400us) + GM tube dead time (200us)
    if ((now - last_pulse_time_us) < ((PIEZO_HALF_CYCLE_US * 2) + GM_DEAD_TIME_US)) {
        return;
    }

    // Roll 16-bit hardware dice and compare against current threshold
    if ((esp_random() & 0xFFFF) < current_threshold) {
        last_pulse_time_us = now;
        total_pulses++;

        // Direct biphasic push-pull snap on piezo (200us + 200us = 400us @ 2.5 kHz)
        gpio_set_level(PIN_PIEZO_A, 1);
        gpio_set_level(PIN_PIEZO_B, 0);
        esp_rom_delay_us(PIEZO_HALF_CYCLE_US);

        gpio_set_level(PIN_PIEZO_A, 0);
        gpio_set_level(PIN_PIEZO_B, 1);
        esp_rom_delay_us(PIEZO_HALF_CYCLE_US);

        gpio_set_level(PIN_PIEZO_A, 0);
        gpio_set_level(PIN_PIEZO_B, 0);

        // Stretch LED flash for 20 ms
        gpio_set_level(PIN_ONBOARD_LED, 0);
        esp_timer_stop(led_off_timer);
        esp_timer_start_once(led_off_timer, LED_FLASH_US);
    }
}

void app_main(void) {
    // 1. Setup GPIOs
    gpio_reset_pin(PIN_ONBOARD_LED);
    gpio_set_direction(PIN_ONBOARD_LED, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_ONBOARD_LED, 1);

    gpio_reset_pin(PIN_PIEZO_A);
    gpio_set_direction(PIN_PIEZO_A, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_PIEZO_A, 0);

    gpio_reset_pin(PIN_PIEZO_B);
    gpio_set_direction(PIN_PIEZO_B, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_PIEZO_B, 0);

    gpio_reset_pin(PIN_GY906_GND);
    gpio_set_direction(PIN_GY906_GND, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_GY906_GND, 0);

    gpio_reset_pin(PIN_GY906_VCC);
    gpio_set_direction(PIN_GY906_VCC, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_GY906_VCC, 1);

    vTaskDelay(pdMS_TO_TICKS(150));

    // 2. Setup I2C master bus
    i2c_master_bus_config_t bus_cfg = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = PIN_GY906_SCL,
        .sda_io_num = PIN_GY906_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus_handle;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus_handle));

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = MLX90614_ADDR,
        .scl_speed_hz = I2C_MASTER_FREQ_HZ,
    };
    i2c_master_dev_handle_t dev_handle;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus_handle, &dev_cfg, &dev_handle));

    // 3. Create hardware timers
    const esp_timer_create_args_t led_timer_args = {
        .callback = &led_off_callback,
        .name = "led_off"
    };
    ESP_ERROR_CHECK(esp_timer_create(&led_timer_args, &led_off_timer));

    const esp_timer_create_args_t tick_timer_args = {
        .callback = &geiger_tick_callback,
        .name = "geiger_tick"
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_timer_args, &tick_timer));

    current_threshold = cpm_to_threshold(CPM_REF);
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, TICK_PERIOD_US));

    ESP_LOGI(TAG, "Termogeiger ready (200us dice roll + crisp 2.5kHz push-pull piezo)");

    float temp_obj = 0.0f;
    float target_cpm = CPM_REF;
    int loop_ticks = 0;

    uint32_t pulse_history[CPM_WINDOW_SEC] = {0};
    int history_idx = 0;
    int valid_seconds = 0;
    uint32_t last_total_pulses = 0;

    while (1) {
        if (mlx90614_read_temp(dev_handle, MLX90614_REG_TOBJ1, &temp_obj) == ESP_OK) {
            target_cpm = calculate_cpm_lut(temp_obj);
            current_threshold = cpm_to_threshold(target_cpm);
        }

        // Every 10 ticks (1 second), update sliding window & log debug info
        if (++loop_ticks >= 10) {
            loop_ticks = 0;

            uint32_t current_total = total_pulses;
            uint32_t pulses_last_sec = current_total - last_total_pulses;
            last_total_pulses = current_total;

            pulse_history[history_idx] = pulses_last_sec;
            history_idx = (history_idx + 1) % CPM_WINDOW_SEC;
            if (valid_seconds < CPM_WINDOW_SEC) {
                valid_seconds++;
            }

            uint32_t window_pulses = 0;
            for (int i = 0; i < valid_seconds; i++) {
                window_pulses += pulse_history[i];
            }

            float estimated_cpm = (window_pulses * 60.0f) / (float)valid_seconds;

            ESP_LOGI(TAG, "Temp: %.2f C | Theoretical: %.1f CPM | Measured (%ds win): %.1f CPM (Win: %lu | Total: %lu)",
                     temp_obj, target_cpm, valid_seconds, estimated_cpm, window_pulses, current_total);
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
