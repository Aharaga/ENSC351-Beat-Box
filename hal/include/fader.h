#ifndef FADER_H
#define FADER_H

// Slide POTs read MCP3208 ADC over SPI (/dev/spider0.0)

// pins of MCP3208
#define FADER_VOLUME_A   0
#define FADER_VOLUME_B   1
#define FADER_CROSSFADE  2 

int fader_init(void);

// Read value from 0.0 to 1.0
float fader_get(int channel);

// returns -1 if SPI transfer fails
int fader_get_raw(int channel);

// Close the SPI device.
void fader_close(void);

#endif