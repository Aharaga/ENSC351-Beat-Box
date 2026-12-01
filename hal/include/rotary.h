#ifndef _ROTARY_H_
#define _ROTARY_H_

// Initialize the background thread monitoring both rotary encoders
void Rotary_init(void);

// Get the current playback speed multiplier for Track A (0.50f to 1.50f, default 1.0f)
float Rotary_getSpeedA(void);

// Get the current playback speed multiplier for Track B (0.50f to 1.50f, default 1.0f)
float Rotary_getSpeedB(void);

// Stop the rotary encoder monitoring thread and release GPIO resources
void Rotary_cleanup(void);

#endif