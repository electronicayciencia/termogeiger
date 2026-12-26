#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"

#define TICK_PERIOD_US      200     // 5000 dice rolls/sec (300,000 rolls/min)
#define BLIND_TICKS         2       // 2 * 200 us = 400 us paralyzable dead time

static const char *TAG = "cal";

// Calibration target points (CPM) covering background, hand, peak, and paralysis
static const float cal_targets[] = {
    10.0f,
    30.0f,
    100.0f,
    500.0f,
    2000.0f,
    10000.0f,
    25000.0f,
    50000.0f,
    75000.0f,
    100000.0f,  // Theoretical peak (p = 1/3)
    125000.0f,
    150000.0f,
    200000.0f,
    250000.0f,
    290000.0f
};

#define NUM_TARGETS (sizeof(cal_targets) / sizeof(cal_targets[0]))

static volatile uint32_t current_threshold = 0;
static volatile uint32_t prng_state = 1;
static volatile uint8_t blind_cnt = 0;
static volatile uint32_t total_pulses = 0;

static uint32_t cpm_to_threshold(float cpm) {
    float ticks_per_min = 60000000.0f / (float)TICK_PERIOD_US;
    float prob = cpm / ticks_per_min;
    if (prob > 1.0f) prob = 1.0f;
    return (uint32_t)(prob * 65535.0f);
}

static void IRAM_ATTR geiger_tick_callback(void *arg) {
    uint32_t x = prng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    prng_state = x;

    bool hit = ((x & 0xFFFF) < current_threshold);

    if (blind_cnt > 0) {
        if (hit) {
            blind_cnt = BLIND_TICKS;
        } else {
            blind_cnt--;
        }
        return;
    }

    if (hit) {
        total_pulses++;
        blind_cnt = BLIND_TICKS;
    }
}

void app_main(void) {
    prng_state = esp_random() | 1;

    const esp_timer_create_args_t tick_timer_args = {
        .callback = &geiger_tick_callback,
        .dispatch_method = ESP_TIMER_ISR,
        .name = "geiger_tick"
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_timer_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, TICK_PERIOD_US));

    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGI(TAG, "Target_CPM | Win(s) | Pulses | Meas_CPM | Meas_CPS");

    for (size_t i = 0; i < NUM_TARGETS; i++) {
        float target = cal_targets[i];
        uint32_t win_s = (target <= 30.0f) ? 60 : (target <= 500.0f) ? 30 : (target <= 5000.0f) ? 15 : 10;

        current_threshold = cpm_to_threshold(target);
        vTaskDelay(pdMS_TO_TICKS(10));

        total_pulses = 0;
        int64_t t0 = esp_timer_get_time();
        vTaskDelay(pdMS_TO_TICKS(win_s * 1000));

        uint32_t pulses = total_pulses;
        double dt_s = (double)(esp_timer_get_time() - t0) / 1000000.0;
        double cps = (double)pulses / dt_s;

        ESP_LOGI(TAG, "%10.1f | %5lu | %6lu | %8.1f | %8.2f",
                 target, (unsigned long)win_s, (unsigned long)pulses, cps * 60.0, cps);
    }

    current_threshold = 0;
    ESP_LOGI(TAG, "DONE");
}
