#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <pthread.h>
#include <errno.h>
#include <gpiod.h>
#include "rotary.h"

// Encoder A (Track A speed): GPIO16 (Pin 36) & GPIO17 (Pin 11)
#define ENC_A_CLK_CHIP "/dev/gpiochip3"
#define ENC_A_CLK_LINE 7
#define ENC_A_DT_CHIP  "/dev/gpiochip3"
#define ENC_A_DT_LINE  8

// Encoder B (Track B speed): GPIO25 (Pin 22) & GPIO26 (Pin 37)
#define ENC_B_CLK_CHIP "/dev/gpiochip2"
#define ENC_B_CLK_LINE 42
#define ENC_B_DT_CHIP  "/dev/gpiochip2"
#define ENC_B_DT_LINE  36

#define SPEED_STEP 0.05f
#define SPEED_MIN  0.50f
#define SPEED_MAX  1.50f

typedef struct {
    struct gpiod_chip *chip;
    struct gpiod_line_request *req;
    unsigned int line;
} RotaryPin;

static pthread_t rotaryThreadID;
static volatile bool isRunning = false;
static float speedA = 1.0f;
static float speedB = 1.0f;
static pthread_mutex_t speedMutex = PTHREAD_MUTEX_INITIALIZER;

float Rotary_getSpeedA(void) {
    pthread_mutex_lock(&speedMutex);
    float val = speedA;
    pthread_mutex_unlock(&speedMutex);
    return val;
}

float Rotary_getSpeedB(void) {
    pthread_mutex_lock(&speedMutex);
    float val = speedB;
    pthread_mutex_unlock(&speedMutex);
    return val;
}

static float clampSpeed(float speed) {
    if (speed < SPEED_MIN) return SPEED_MIN;
    if (speed > SPEED_MAX) return SPEED_MAX;
    return speed;
}

static bool openInputPin(RotaryPin *pin, const char *chipPath, unsigned int line) {
    pin->chip = gpiod_chip_open(chipPath);
    if (!pin->chip) {
        perror("Rotary ERROR: Open chip failed");
        return false;
    }

    struct gpiod_line_settings *settings = gpiod_line_settings_new();
    struct gpiod_line_config *line_cfg = gpiod_line_config_new();
    struct gpiod_request_config *req_cfg = gpiod_request_config_new();

    gpiod_line_settings_set_direction(settings, GPIOD_LINE_DIRECTION_INPUT);
    gpiod_line_settings_set_bias(settings, GPIOD_LINE_BIAS_PULL_UP);
    gpiod_line_config_add_line_settings(line_cfg, &line, 1, settings);
    gpiod_request_config_set_consumer(req_cfg, "rotary-encoder");

    pin->req = gpiod_chip_request_lines(pin->chip, req_cfg, line_cfg);
    pin->line = line;

    gpiod_request_config_free(req_cfg);
    gpiod_line_config_free(line_cfg);
    gpiod_line_settings_free(settings);

    if (!pin->req) {
        perror("Rotary ERROR: Request line failed");
        gpiod_chip_close(pin->chip);
        pin->chip = NULL;
        return false;
    }
    return true;
}

static void closeInputPin(RotaryPin *pin) {
    if (pin->req) {
        gpiod_line_request_release(pin->req);
        pin->req = NULL;
    }
    if (pin->chip) {
        gpiod_chip_close(pin->chip);
        pin->chip = NULL;
    }
}

static int readPin(RotaryPin *pin) {
    return gpiod_line_request_get_value(pin->req, pin->line);
}

static void* rotaryThreadFunc(void* arg) {
    (void)arg;
    RotaryPin clkA = {0}, dtA = {0}, clkB = {0}, dtB = {0};

    if (!openInputPin(&clkA, ENC_A_CLK_CHIP, ENC_A_CLK_LINE) ||
        !openInputPin(&dtA,  ENC_A_DT_CHIP,  ENC_A_DT_LINE)  ||
        !openInputPin(&clkB, ENC_B_CLK_CHIP, ENC_B_CLK_LINE) ||
        !openInputPin(&dtB,  ENC_B_DT_CHIP,  ENC_B_DT_LINE)) {
        closeInputPin(&clkA);
        closeInputPin(&dtA);
        closeInputPin(&clkB);
        closeInputPin(&dtB);
        return NULL;
    }

    int lastClkA = readPin(&clkA);
    int lastClkB = readPin(&clkB);

    while (isRunning) {
        int currClkA = readPin(&clkA);
        int currDtA  = readPin(&dtA);
        int currClkB = readPin(&clkB);
        int currDtB  = readPin(&dtB);

    if (currClkA != lastClkA) {
            if (currClkA == 1) {
                pthread_mutex_lock(&speedMutex);
                float newSpeedA = clampSpeed(speedA + (currDtA == 0 ? SPEED_STEP : -SPEED_STEP));
                bool changed = (newSpeedA != speedA);
                speedA = newSpeedA;
                pthread_mutex_unlock(&speedMutex);

                if (changed) {
                    printf("\rSpeed A: %3.0f%%  |  Speed B: %3.0f%% \n", newSpeedA * 100.0f, Rotary_getSpeedB() * 100.0f);
                    fflush(stdout);
                }
            }
            lastClkA = currClkA;
        }

        if (currClkB != lastClkB) {
            if (currClkB == 1) {
                pthread_mutex_lock(&speedMutex);
                float newSpeedB = clampSpeed(speedB + (currDtB == 0 ? SPEED_STEP : -SPEED_STEP));
                bool changed = (newSpeedB != speedB);
                speedB = newSpeedB;
                pthread_mutex_unlock(&speedMutex);

                if (changed) {
                    printf("\rSpeed A: %3.0f%%  |  Speed B: %3.0f%% \n", Rotary_getSpeedA() * 100.0f, newSpeedB * 100.0f );
                    fflush(stdout);
                }
            }
            lastClkB = currClkB;
        }

        usleep(1000);
    }

    closeInputPin(&clkA);
    closeInputPin(&dtA);
    closeInputPin(&clkB);
    closeInputPin(&dtB);
    return NULL;
}

void Rotary_init(void) {
    isRunning = true;
    pthread_create(&rotaryThreadID, NULL, &rotaryThreadFunc, NULL);
}

void Rotary_cleanup(void) {
    isRunning = false;
    pthread_join(rotaryThreadID, NULL);
}