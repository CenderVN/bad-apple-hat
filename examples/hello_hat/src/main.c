#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include <pico/stdlib.h>
#include <FreeRTOS.h>
#include <task.h>

#include "hardware/pwm.h"
#include "tkjhat/sdk.h"
#include "video.h"
#include "video_audio.h"
#include "tkjhat/ssd1306.h"

// Master synchronization index
volatile int current_frame_idx = 0;

/* ===================================
 * DECOMPRESSION LOGIC
 * =================================== */
void decompress_rle_frame(uint8_t *output_buffer, const uint8_t *rle_data, uint16_t rle_size) {
    uint16_t out_idx = 0;
    for (uint16_t i = 0; i < rle_size; i += 2) {
        uint8_t count = rle_data[i];
        uint8_t value = rle_data[i+1];
        for (uint8_t j = 0; j < count; j++) {
            if (out_idx < 1024) { // Buffer safety for 128x64 display
                output_buffer[out_idx++] = value;
            }
        }
    }
}

/* ===================================
 * BUZZER (PWM) LOGIC
 * =================================== */
void buzzer_init_pwm() {
    gpio_set_function(BUZZER_PIN, GPIO_FUNC_PWM);
    uint slice_num = pwm_gpio_to_slice_num(BUZZER_PIN);
    
    pwm_config config = pwm_get_default_config();
    pwm_config_set_clkdiv(&config, 125.0f); // 1MHz base
    pwm_init(slice_num, &config, true);
}

void buzzer_set_freq(uint32_t freq) {
    if (freq < 10) { 
        pwm_set_gpio_level(BUZZER_PIN, 0); 
    } else {
        uint32_t wrap = 1000000 / freq; 
        pwm_set_wrap(pwm_gpio_to_slice_num(BUZZER_PIN), wrap);
        pwm_set_gpio_level(BUZZER_PIN, wrap / 2); // 50% duty cycle
    }
}

/* ===================================
 * FREERTOS TASKS
 * =================================== */

static void display_task(void *arg) {
    (void)arg;
    ssd1306_t disp;

    // Initialize display hardware
    disp.external_vcc = false;
    ssd1306_init(&disp, 128, 64, 0x3C, i2c_default);
    ssd1306_poweron(&disp);
    ssd1306_clear(&disp);

    uint32_t data_offset = 0;
    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xFrequency = pdMS_TO_TICKS(100); // 10 FPS

    for (int i = 0; i < FRAME_COUNT; i++) {
        current_frame_idx = i; // Tell buzzer which note to play

        decompress_rle_frame(disp.buffer, &video_data[data_offset], frame_sizes[i]);
        ssd1306_show(&disp);
        
        data_offset += frame_sizes[i];

        // Maintain constant 10 FPS
        vTaskDelayUntil(&xLastWakeTime, xFrequency);
    }
    
    buzzer_set_freq(0); // Ensure silence when done
    vTaskDelete(NULL);
}

static void buzzer_task(void *arg) {
    (void)arg;
    buzzer_init_pwm();

    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xFrequency = pdMS_TO_TICKS(100);

    while (1) {
        if (current_frame_idx < FRAME_COUNT) {
            uint16_t freq = video_audio[current_frame_idx];
            buzzer_set_freq(freq);
        } else {
            buzzer_set_freq(0); 
        }

        vTaskDelayUntil(&xLastWakeTime, xFrequency);
    }
}

/* ===================================
 * MAIN ENTRY POINT
 * =================================== */
int main() {
    stdio_init_all();
    init_hat_sdk(); 
    
    sleep_ms(500); 

    // Priorities: Display (3) drives the clock, Buzzer (2) follows
    xTaskCreate(display_task, "display", 4096, NULL, 3, NULL);
    xTaskCreate(buzzer_task,  "buzzer",  1024, NULL, 2, NULL);

    vTaskStartScheduler();

    while (1); 
    return 0;
}