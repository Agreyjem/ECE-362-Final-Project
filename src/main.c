#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "lcd.h"
#include <stdio.h>
#include <string.h>
#include <math.h>   
#include "header.h"
#include "uartcustom.h" // uartcustom includes header 
#include "spinning.h"
#include "audio.h"
#include "motor.h"

#define THRESH 500
#define PIN_ROLE   19

BeybladeConfig configbeyblade(void);

// Own state enum so we don't depend on what spinning.h defines.
typedef enum { GS_WAIT, GS_START, GS_CHOOSE, GS_BATTLE, GS_END } game_state_t;

static game_state_t state;
static bool is_leader;

static BeybladeConfig p1_config;   // leader's player
static BeybladeConfig p2_config;   // follower's player
static bool chosen  = false;       // this board finished configbeyblade()
static bool have_p2 = false;       // leader only: follower config received
static bool have_p1 = false;       // follower only: leader config received
static uint8_t winner = 0;         // 0 = tie, 1 = player 1, 2 = player 2
static bool winner_sent = false;   // leader only
static int  frame_count = 0;
static float angleLeader = 0;
static float speedLeader = 0;
static float angleFollower = 0;
static float speedFollower = 0;
static bool startedCapture = false;
static bool  have_leader_launch   = false;  
static bool  have_follower_launch = false; 
static Body bodies[N_BODIES];
static bool launch_started = false;  
static bool launched = false;  
static bool shown_waiting = false;
Picture* load_image(const char* image_data);
void free_image(Picture* pic);


// ============================== Role detection ==============================
// Runs once at boot. Same binary on both boards; a jumper decides the role.
static void init_role(int pin_role) {
    gpio_init(pin_role);
    gpio_set_dir(pin_role, GPIO_IN);
    gpio_pull_up(pin_role);
    sleep_ms(5);                       // let the pull-up settle
    is_leader = gpio_get(pin_role);    // high = leader, jumpered low = follower
}

// Returns true once this board's launch is captured.
static bool capture_launch_step(float *speed, float *angle) {
    if (launched) return true;
    if (!launch_started) {
        start_dcollect();
        launch_started = true;
    }
    launch_capture_status_t st = update_dcollect(speed, angle);
    if (st == LAUNCH_CAPTURE_ERROR) {
        panic("Launch sensor read failed");   // or show an error on the LCD instead
    }
    if (st == LAUNCH_CAPTURE_READY) launched = true;
    else sleep_ms(15);                              // matches your test main
    return launched;
}
// Make things easier to keep track of for each "body".
int handle_collision(Body *a, Body *b) {
    float dx = b->x - a->x;
    float dy = b->y - a->y;

    float distance = sqrtf(dx * dx + dy * dy);
    float min_distance = a->radius + b->radius;

    if (distance >= min_distance || distance == 0.0f)
        return 0;

    // Collision normal
    float nx = dx / distance;
    float ny = dy / distance;

    // Relative velocity
    float rvx = b->vx - a->vx;
    float rvy = b->vy - a->vy;

    // Relative velocity along collision normal
    float vel_normal = rvx * nx + rvy * ny;

    // Ignore if bodies are already separating
    if (vel_normal > 0)
        return 0;

    // Coefficient of restitution
    float e = fminf(a->restitution, b->restitution);

    // Calculate impulse
    float impulse = -(1.0f + e) * vel_normal /
                    (1.0f/a->mass + 1.0f/b->mass);

    // Update velocities
    a->vx -= impulse * nx / a->mass;
    a->vy -= impulse * ny / a->mass;

    b->vx += impulse * nx / b->mass;
    b->vy += impulse * ny / b->mass;

    // Correct overlapping positions
    float overlap = min_distance - distance;
    float total_mass = a->mass + b->mass;

    a->x -= nx * overlap * (b->mass / total_mass);
    a->y -= ny * overlap * (b->mass / total_mass);

    b->x += nx * overlap * (a->mass / total_mass);
    b->y += ny * overlap * (a->mass / total_mass);

    return 1;

}
static void reset_bodies(void) {
    bodies[0] = (Body){ .x=120.0f, .y=100.0f, .vx= speedLeader/100, .vy= speedLeader/100, .mass=20.0f,
                        .radius=10, .restitution=1, .outcolor=RED,  .incolor=BLUE };
    bodies[1] = (Body){ .x=180.0f, .y=250.0f, .vx=-speedFollower/100, .vy=-speedFollower/100, .mass=25.0f,
                        .radius=10, .restitution=1, .outcolor=LIME, .incolor=RED };
}

static void erase_body(const Body *b) {
    LCD_Circle(b->x, b->y, b->radius, 0, BLACK);
    LCD_Circle(b->x, b->y, 5, 0, BLACK);
}

// ============================== Screens / transitions ==============================
static void drain_rx(void) {
    uint8_t b;
    while (uart_rx_pop(&b)) {}
}

static void show_result(uint8_t w) {
    LCD_Clear(BLACK);
    LCD_DrawString(30, 150, CYAN, BLACK, "THANK YOU FOR PLAYING", 16, 1);
    if (w == 1)      LCD_DrawString(90, 170, CYAN, BLACK, "Player 1 Won!", 16, 1);
    else if (w == 2) LCD_DrawString(90, 170, CYAN, BLACK, "Player 2 Won!", 16, 1);
    else             LCD_DrawString(90, 170, CYAN, BLACK, "Tie!",     16, 1);
}

static void enter_wait(void) {            // follower idle screen
    state = GS_WAIT;
    LCD_Clear(BLACK);
    LCD_DrawString(30, 150, CYAN, BLACK, "Waiting for opponent", 16, 1);
}

static void enter_start(void) {           // leader title screen + HELLO retries
    state = GS_START;
    sound_init();
    play_start();
    sound_wait();
    LCD_Clear(BLACK);
    LCD_DrawString(90, 150, CYAN, BLACK, "BEYBLADE", 16, 1);
}

static void enter_choose(void) {
    chosen = have_p1 = have_p2 = false;
    launch_started = false;
    launched = false;
    have_follower_launch = false;
    shown_waiting = false;
    speedLeader = 0;
    angleLeader = 0;
    speedFollower = 0;
    angleFollower = 0;
    state = GS_CHOOSE;
    memset(&p1_config, 0, sizeof(p1_config));
    memset(&p2_config, 0, sizeof(p2_config));
    chosen = have_p1 = have_p2 = false;
    LCD_Clear(BLACK);
}

static void enter_battle(void) {
    state = GS_BATTLE;
    reset_bodies();
    frame_count = 0;
    LCD_Clear(BLACK);
}

static void enter_end_leader(void) {
    state = GS_END;
    LCD_Clear(BLACK);

    winner = (uint8_t)determineWinner(angleLeader, speedLeader,
                                      angleFollower, speedFollower,
                                      p1_config, p2_config);
    winner_sent = false;
    show_result(winner);
}

// ============================== Follower message handler ==============================
static void handle_incoming_as_follower(void) {
    frame_t f;
    if (!poll_frame(&f)) return;

    switch (f.cmd) {
    case CMD_HELLO:
        send_ack(CMD_HELLO);
        if (state != GS_CHOOSE) enter_choose();   // idempotent: retries don't wipe a choice
        break;

    case CMD_GET_CONFIG:
        if (state == GS_CHOOSE && chosen) {
            uint8_t buf[CONFIG_WIRE_SIZE];
            pack_config(&p2_config, buf);
            send_frame(CMD_CONFIG_RESP, buf, sizeof(buf));
        }
        break;

    case CMD_GET_LAUNCH:
        if (state == GS_CHOOSE && launched) {
            uint8_t buf[8];
            memcpy(buf,     &angleFollower, 4);
            memcpy(buf + 4, &speedFollower, 4);
            send_frame(CMD_LAUNCH_RESP, buf, sizeof(buf));
        }
        break;

    case CMD_CONFIG:
        if (unpack_config(&f, &p1_config)) {
            have_p1 = true;
            send_ack(CMD_CONFIG);
        }
        break;

    case CMD_START:
        if (have_p1 && chosen) {
            send_ack(CMD_START);
            if (state != GS_BATTLE) enter_battle();   // ACK duplicates, don't restart
        }
        break;

    case CMD_WINNER:
        send_ack(CMD_WINNER);
        if (f.len == 1 && state != GS_END) {
            winner = f.data[0];
            state = GS_END;
            show_result(winner);
        }
        break;
    }
}

int main(void) {
    init_uart();
    init_uart_irq();
    init_spi_lcd();
    init_dcollect();
    start_dcollect();
    LCD_Setup();
    LCD_Clear(BLACK);

    init_role(PIN_ROLE);
    if (is_leader) enter_start();
    else enter_wait();

    for (;;) {
        // Only the follower polls frames here. The leader uses
        // send_reliable()/request_slave_config(), which read the replies themselves.
        if (!is_leader) handle_incoming_as_follower();

        switch (state) {

        case GS_WAIT:                        
            break;

        case GS_START:                        // leader
            if (send_reliable(CMD_HELLO, NULL, 0)) enter_choose();
            else sleep_ms(200);               
            break;

        case GS_CHOOSE:
            if (is_leader) {
                if (!chosen) {
                    p1_config = configbeyblade();
                    chosen = true;
                    LCD_Clear(BLACK);
                    LCD_DrawString(40, 150, CYAN, BLACK, "Launch your Beyblade!", 16, 1);
                }
                // leader's own launch (loops back through here until READY)
                // update_dcollect(&speedLeader, &angleLeader);
                
                if (!capture_launch_step(&speedLeader, &angleLeader)) break;

                if (!have_p2) {
                    if (!request_slave_config(&p2_config)) { sleep_ms(150); break; }
                    have_p2 = true;
                }
                if (!have_follower_launch) {
                    if (!request_slave_launch(&angleFollower, &speedFollower)) {
                        sleep_ms(150);
                        break;
                    }
                    have_follower_launch = true;
                }
                uint8_t buf[CONFIG_WIRE_SIZE];
                pack_config(&p1_config, buf);
                if (send_reliable(CMD_CONFIG, buf, sizeof(buf)) &&
                    send_reliable(CMD_START, NULL, 0)) {
                    enter_battle();
                } else {
                    sleep_ms(200);
                }

            } else {
                if (!chosen) {
                    p2_config = configbeyblade();
                    chosen = true;
                    drain_rx();
                    LCD_Clear(BLACK);
                    LCD_DrawString(40, 150, CYAN, BLACK, "Launch your Beyblade!", 16, 1);
                }
                if (!capture_launch_step(&speedFollower, &angleFollower)) break;
                // update_dcollect(&speedFollower, &angleFollower);
                if (launched && !shown_waiting) {   // optional: static bool, redraw once
                    LCD_Clear(BLACK);
                    LCD_DrawString(30, 150, CYAN, BLACK, "Waiting for opponent", 16, 1);
                    shown_waiting = true;
                }
            }
            break;

        case GS_BATTLE:
            for (int i = 0; i < N_BODIES; i++)
                for (int j = i + 1; j < N_BODIES; j++)
                    if (handle_collision(&bodies[i], &bodies[j])) LCD_Clear(BLACK);

            for (int i = 0; i < N_BODIES; i++) {
                Body *b = &bodies[i];
                if (b->x - b->radius < 0) {
                    erase_body(b);
                    b->x = b->radius;
                    b->vx = fabsf(b->vx) * b->restitution;
                }
                if (b->x + b->radius >= 240) {
                    erase_body(b);
                    b->x = 240 - b->radius;
                    b->vx = -fabsf(b->vx) * b->restitution;
                }
                if (b->y - b->radius < 0) {
                    erase_body(b);
                    b->y = b->radius;
                    b->vy = fabsf(b->vy) * b->restitution;
                }
                if (b->y + b->radius >= 320) {
                    erase_body(b);
                    b->y = 320 - b->radius;
                    b->vy = -fabsf(b->vy) * b->restitution;  
                }
            }

            for (int i = 0; i < N_BODIES; i++) {
                Body *b = &bodies[i];
                int old_x = (int)b->x;
                int old_y = (int)b->y;
                b->x += b->vx * DT * 350;
                b->y += b->vy * DT * 350;

                LCD_Circle(old_x, old_y, b->radius, 0, BLACK);
                LCD_Circle(old_x, old_y, 5, 0, BLACK);
                LCD_Circle((uint16_t)b->x, (uint16_t)b->y, b->radius, 0, b->outcolor);
                LCD_Circle((uint16_t)b->x, (uint16_t)b->y, 5, 0, b->incolor);
            }
            // Leader decides when the match ends. Follower stays in the battle
            // until CMD_WINNER arrives (handled above).
            if (is_leader && ++frame_count > THRESH) 
            {
                // play_winner();
                // sound_wait();
                enter_end_leader();
            }
            break;

        case GS_END:
            if (is_leader) {
                if (!winner_sent) {
                    if (send_reliable(CMD_WINNER, &winner, 1)) 
                    {
                    winner_sent = true;
                    sound_init();
                    play_winner();
                    sound_wait();
                    }
                    else { sleep_ms(200); play_loser(); sound_wait(); break; }
                }
                sleep_ms(3000);
                enter_start();                
            }
            break;
        }
    }
}