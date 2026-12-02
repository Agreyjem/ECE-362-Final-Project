#include <math.h>
#include <stdint.h>
#include <stdbool.h>

#include "pico/stdlib.h"
#include "hardware/adc.h"
#include "hardware/structs/adc.h"
#include "motor.h"
#include "mpu.h"

#define CAPTURE_WINDOW_US   5000000u   // same 5 s window the old timer ISR used
#define ADC_MAX             1
#define ANGLE_MAX_DEG       1     // angle normalization range

// Which axis counts as "the" launch angle. 0 = x, 1 = y, 2 = z.
#define LAUNCH_ANGLE_AXIS   0

static bool     initialized = false;
static bool     running     = false;
static uint64_t deadline_us = 0;

static absolute_time_t prev_time;
static float cur_x, cur_y, cur_z;      // integrated orientation

static int   peak_adc;
static float peak_angle;               // raw degrees at the moment of peak speed

static void init_adc_freerun(void) {
    adc_init();
    adc_gpio_init(45);
    adc_select_input(5);
    adc_run(true);                     // free-running, 96-cycle, ~500 kS/s
}

bool init_dcollect(void) {
    // No stdio_init_all() here: main owns stdio/UART setup.
    init_adc_freerun();
    mpu6050_init();
    initialized = true;
    running = false;
    return true;
}

void start_dcollect(void) {
    cur_x = cur_y = cur_z = 0.0f;
    peak_adc = 0;
    peak_angle = 0.0f;
    adc_run(true);
    prev_time = get_absolute_time();
    deadline_us = time_us_64() + CAPTURE_WINDOW_US;
    running = true;
}

void update_dcollect(float *speed, float *angle) {
    if (!initialized) return LAUNCH_CAPTURE_ERROR;
    if (!running)     return LAUNCH_CAPTURE_IDLE;

    // One step: sample ADC, advance the orientation estimate.
    while (time_us_64() < deadline_us) {
        int result = (int)adc_hw->result;
    
        update_orientation(&cur_x, &cur_y, &cur_z, prev_time);
        prev_time = get_absolute_time();
    
        float a = (LAUNCH_ANGLE_AXIS == 0) ? cur_x :
                  (LAUNCH_ANGLE_AXIS == 1) ? cur_y : cur_z;
    
        if (result > peak_adc) {
            peak_adc = result;
            peak_angle = a;
        }
    }
    // if (time_us_64() > deadline_us) return LAUNCH_CAPTURE_RUNNING;

    // Window over: normalize and hand back the result.
    float s = (float)((4 * peak_adc / ADC_MAX) - 100);
    float n = fabsf(peak_angle) / ANGLE_MAX_DEG;
    if (s > 100.0f) s = 100.0f;
    if (s < 10) s = 10;
    if (n > 180.0f) n = 180.0f;

    *speed = s;
    *angle = n;
    running = false;
    adc_run(false);
    return;
}