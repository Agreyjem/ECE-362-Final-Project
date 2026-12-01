#ifndef MPU_H
#define MPU_H

#include <stdbool.h>
#include "pico/stdlib.h" 

void update_orientation(float *angle_x, float *angle_y, float *angle_z, absolute_time_t previous_time);
void mpu6050_init(void);
void mpu6050_read_gyro(float *gx, float *gy, float *gz);
// double mpu_getreading(void);

#endif