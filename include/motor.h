#ifndef MOTOR_H
#define MOTOR_H

#include <stdbool.h>

typedef enum {
    LAUNCH_CAPTURE_IDLE = 0,   // start_dcollect() not called yet
    LAUNCH_CAPTURE_RUNNING,    // still inside the capture window
    LAUNCH_CAPTURE_READY,      // speed/angle outputs are valid
    LAUNCH_CAPTURE_ERROR
} launch_capture_status_t;

bool init_dcollect(void);
void start_dcollect(void);
launch_capture_status_t update_dcollect(float *speed, float *angle);

#endif