#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"

#define PIN_NTC_GND     GPIO_NUM_1    // Consecutive pin 1 -> Virtual GND
#define PIN_NTC_ADC     GPIO_NUM_0    // Consecutive pin 0 -> ADC input
#define ADC_CHANNEL     ADC_CHANNEL_0 // GPIO 0 maps to ADC1_CH0

#define SAMPLE_INTERVAL_MS  500       // Time between readings (500ms or 1000ms)

static const char *TAG = "termogeiger";

void app_main(void) {
    // 1. Configure GPIO 1 as virtual GND
    gpio_reset_pin(PIN_NTC_GND);
    gpio_set_direction(PIN_NTC_GND, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_NTC_GND, 0);

    // 2. Initialize ADC1
    adc_oneshot_unit_handle_t adc1_handle;
    adc_oneshot_unit_init_cfg_t init_config = { .unit_id = ADC_UNIT_1 };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&init_config, &adc1_handle));

    // 3. Configure ADC channel (GPIO 0)
    adc_oneshot_chan_cfg_t config = {
        .bitwidth = ADC_BITWIDTH_DEFAULT,
        .atten = ADC_ATTEN_DB_12,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc1_handle, ADC_CHANNEL, &config));

    // 4. Enable internal Pull-Up (~45k)
    gpio_set_pull_mode(PIN_NTC_ADC, GPIO_PULLUP_ONLY);

    ESP_LOGI(TAG, "Termogeiger ready. Reading GPIO 0...");

    int raw = 0;

    while (1) {
        gpio_pullup_en(PIN_NTC_ADC);
        ESP_ERROR_CHECK(adc_oneshot_read(adc1_handle, ADC_CHANNEL, &raw));
        
        ESP_LOGI(TAG, "ADC Raw: %d", raw);

        vTaskDelay(pdMS_TO_TICKS(SAMPLE_INTERVAL_MS));
    }
}
