// #include <stdio.h>
// #include "pico/stdlib.h"
// #include "motor.h"

// int main()
// {
//     stdio_init_all();
//     if (!init_dcollect()) {
//         panic("Failed to initialize launch sensors");
//     }

//     for(;;) {
//         float speed = 0.0f;
//         float angle = 0.0f;
//         launch_capture_status_t status;

//         start_dcollect();
//         do {
//             status = update_dcollect(&speed, &angle);
//             if (status == LAUNCH_CAPTURE_ERROR) {
//                 panic("Launch sensor read failed");
//             }
//             sleep_ms(15);
//         } while (status != LAUNCH_CAPTURE_READY);

//         printf("Normalized speed: %.3f, normalized angle: %.3f\n",
//                speed, angle);
//     }
// }