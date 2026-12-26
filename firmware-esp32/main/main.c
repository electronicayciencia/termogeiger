#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_random.h"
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
#define LED_FLASH_TICKS         100     // 100 * 200 us = 20 ms visual pulse stretcher
#define BLIND_TICKS             2       // 2 * 200 us = 400 us paralyzable dead time

// Sliding window for real-time CPM estimation (10s window)
#define CPM_WINDOW_SEC          10

#define I2C_MASTER_FREQ_HZ      100000
#define MLX90614_ADDR           0x5A
#define MLX90614_REG_TA         0x06    // Ambient temperature register
#define MLX90614_REG_TOBJ1      0x07    // Object temperature register

static const char *TAG = "termogeiger";

typedef struct {
    float temp_c;
    float cpm;
} cal_point_t;

// Absolute temperature calibration lookup table (T_obj in °C)
// Calibrated against empirical ESP32-C3 dead-time curve (peak @ 100 °C = ~44,450 real CPM)
static const cal_point_t cpm_lut[] = {
    {  -5.0f,      8.0f },  // Freezing / ice -> minimal background (~8 real CPM)
    {  12.0f,     18.0f },  // Cold room -> low background (~18 real CPM)
    {  20.0f,     30.0f },  // Normal room temp -> standard background (~30 real CPM)
    {  28.0f,     65.0f },  // Warm room -> medium-high background (~65 real CPM)
    {  36.0f,    400.0f },  // Body temperature -> low-medium activity (~399 real CPM, ~6.6/s)
    {  48.0f,   1200.0f },  // Warm object -> brisk clicking (~1,190 real CPM, ~20/s)
    {  60.0f,   3000.0f },  // Hot beverage (60 °C) -> medium activity (~2,940 real CPM, ~49/s)
    {  80.0f,  15000.0f },  // Very hot -> brisk high activity (~13,538 real CPM, ~226/s)
    {  90.0f,  45000.0f },  // Near boiling -> intense crackle (~32,513 real CPM, ~542/s)
    { 100.0f, 100000.0f },  // Boiling point -> PEAK activity (~44,450 real CPM, ~741/s)
    { 180.0f, 160000.0f },  // High heat -> paralysis onset (~34,800 real CPM, dropping rate)
    { 260.0f, 240000.0f },  // Severe heat -> heavy saturation (~9,600 real CPM, sputtering)
    { 380.0f, 295000.0f },  // MLX90614 max ceiling -> complete paralysis (~80 real CPM, ~1.3/s)
};


#define LUT_SIZE (sizeof(cpm_lut) / sizeof(cpm_lut[0]))
#define CPM_REF  30.0f

static volatile uint32_t current_threshold = 0; // 16-bit threshold (0..65535)
static volatile uint32_t prng_state = 1;        // Fast xorshift32 PRNG state for ISR
static volatile uint8_t wave_step = 0;          // 2: invert polarity, 1: set LOW, 0: idle
static volatile uint8_t blind_cnt = 0;          // Paralyzable dead-time counter (resets on any hit)
static volatile uint8_t led_ticks = 0;          // Countdown ticks for LED pulse stretcher
static volatile uint32_t total_pulses = 0;

static esp_err_t mlx90614_read_temp(i2c_master_dev_handle_t dev_handle, uint8_t reg, float *temp_c) {
    uint8_t data[3] = {0};
    esp_err_t err = i2c_master_transmit_receive(dev_handle, &reg, 1, data, 3, 100);
    if (err != ESP_OK) return err;

    uint16_t raw = ((uint16_t)data[1] << 8) | data[0];
    if (raw & 0x8000) return ESP_ERR_INVALID_RESPONSE;

    *temp_c = (raw * 0.02f) - 273.15f;
    return ESP_OK;
}

static float calculate_cpm_lut(float obj_temp) {
    if (obj_temp <= cpm_lut[0].temp_c) return cpm_lut[0].cpm;
    if (obj_temp >= cpm_lut[LUT_SIZE - 1].temp_c) return cpm_lut[LUT_SIZE - 1].cpm;

    for (size_t i = 0; i < LUT_SIZE - 1; i++) {
        if (obj_temp >= cpm_lut[i].temp_c && obj_temp <= cpm_lut[i + 1].temp_c) {
            float ratio = (obj_temp - cpm_lut[i].temp_c) / (cpm_lut[i + 1].temp_c - cpm_lut[i].temp_c);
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

// High-resolution ISR with independent waveform driver and paralyzable dead-time (every 200 us)
static void IRAM_ATTR geiger_tick_callback(void *arg) {
    // 0. Non-blocking LED pulse stretcher countdown
    if (led_ticks > 0) {
        if (--led_ticks == 0) {
            gpio_set_level(PIN_ONBOARD_LED, 1); // Active LOW -> OFF
        }
    }

    // 1. Advance active biphasic piezo waveform (400 us total @ 2.5 kHz)
    if (wave_step == 2) {
        gpio_set_level(PIN_PIEZO_A, 0);
        gpio_set_level(PIN_PIEZO_B, 1);
        wave_step = 1;
    } else if (wave_step == 1) {
        gpio_set_level(PIN_PIEZO_A, 0);
        gpio_set_level(PIN_PIEZO_B, 0);
        wave_step = 0;
    }

    // 2. Fast xorshift32 PRNG roll on every tick
    uint32_t x = prng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    prng_state = x;

    bool hit = ((x & 0xFFFF) < current_threshold);

    // 3. Paralyzable GM tube dead-time window (resets on any incoming hit)
    if (blind_cnt > 0) {
        if (hit) {
            blind_cnt = BLIND_TICKS; // Re-ionization extends dead time silently
        } else {
            blind_cnt--;
        }
        return;
    }

    // 4. Ready state: trigger acoustic click and start dead-time window on hit
    if (hit) {
        total_pulses++;
        wave_step = 2;
        blind_cnt = BLIND_TICKS;

        // First half-cycle of biphasic push-pull snap
        gpio_set_level(PIN_PIEZO_A, 1);
        gpio_set_level(PIN_PIEZO_B, 0);

        // Stretch LED flash for 20 ms (100 ticks)
        gpio_set_level(PIN_ONBOARD_LED, 0);
        led_ticks = LED_FLASH_TICKS;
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

    // 3. Seed fast PRNG and create hardware ISR timer
    prng_state = esp_random() | 1; // Ensure non-zero seed

    const esp_timer_create_args_t tick_timer_args = {
        .callback = &geiger_tick_callback,
        .dispatch_method = ESP_TIMER_ISR,
        .name = "geiger_tick"
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_timer_args, &tick_timer));

    current_threshold = cpm_to_threshold(CPM_REF);
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, TICK_PERIOD_US));

    ESP_LOGI(TAG, "Termogeiger ready (Absolute Temp Mode + paralyzable dead-time)");

    float temp_obj = 20.0f;
    float temp_amb = 20.0f;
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

        // Read ambient temperature purely for diagnostic logging
        mlx90614_read_temp(dev_handle, MLX90614_REG_TA, &temp_amb);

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

            ESP_LOGI(TAG, "Obj: %.2f C | Amb: %.2f C | Theo: %.1f CPM | Meas (%ds): %.1f CPM",
                     temp_obj, temp_amb, target_cpm, valid_seconds, estimated_cpm);
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
