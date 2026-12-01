#include <stdio.h>
#include <stdbool.h>
#include <unistd.h>
#include <signal.h>

#include "audio.h"
#include "display.h"
#include "button.h"
#include "fader.h"
#include "rotary.h"

#define FADER_CH_A      0
#define FADER_CH_B      1
#define FADER_CH_CROSS  2

static volatile sig_atomic_t running = 1;

// Stop the program when Ctrl+C is pressed
static void stopProgram(int sig)
{
    (void)sig;
    running = 0;
}

int main(void)
{
    signal(SIGINT, stopProgram);

    printf("Starting DJ Mixer...\n");

    // Initialize SPI with faders (MCP3208)
    if (fader_init() < 0) {
        fprintf(stderr, "Fader initialization failed\n");
        return 1;
    }

    // Initialize the four buttons
    if (!button_init()) {
        fprintf(stderr, "Button initialization failed\n");
        fader_close();
        return 1;
    }

    // Start the OLED
    display_init();

    // Start the rotary encoder monitoring thread
    Rotary_init();

// Define the track lists for each deck (add any new 44.1kHz 16-bit stereo .wav files here)
    const char *tracksA[] = {
        "tracks/IamTheFire.wav",
        "tracks/jolene.wav",
        "tracks/myHouse.wav",
        "tracks/callMeMaybe.wav",
        "tracks/spinMeRound.wav"
    };
    const char *tracksB[] = {
        "tracks/IMissTheMisery.wav",
        "tracks/9to5.wav",
        "tracks/holdingOutForAHero.wav",
        "tracks/promiscuous.wav"
    };

    const int numTracksA = sizeof(tracksA) / sizeof(tracksA[0]);
    const int numTracksB = sizeof(tracksB) / sizeof(tracksB[0]);
    int indexA = 0;
    int indexB = 0;

    // Start the audio engine with the first track in each list
    if (!Audio_init(tracksA[indexA], tracksB[indexB])) {
        Rotary_cleanup();
        button_cleanup();
        display_close();
        fader_close();
        return 1;
    }

    int displayCounter = 0;
    bool playingA = true;
    bool playingB = true;

    while (running) {
        // Check for new button presses
        if (button_was_pressed(BUTTON_A_PLAY)) {
            playingA = !playingA;
            printf("Track A: %s\n", playingA ? "Playing" : "Paused");
        }

        if (button_was_pressed(BUTTON_A_NEXT)) {
            indexA = (indexA + 1) % numTracksA;
            if (Audio_setTrackA(tracksA[indexA])) {
                printf("Track A switched to: %s\n", tracksA[indexA]);
            }
        }

        if (button_was_pressed(BUTTON_B_PLAY)) {
            playingB = !playingB;
            printf("Track B: %s\n", playingB ? "Playing" : "Paused");
        }

        if (button_was_pressed(BUTTON_B_NEXT)) {
            indexB = (indexB + 1) % numTracksB;
            if (Audio_setTrackB(tracksB[indexB])) {
                printf("Track B switched to: %s\n", tracksB[indexB]);
            }
        }

        // Read normalized fader positions (0.0 to 1.0)
        float volumeA = fader_get(FADER_CH_A);
        float volumeB = fader_get(FADER_CH_B);
        float crossfade = fader_get(FADER_CH_CROSS);

        if (volumeA < 0.0f || volumeB < 0.0f || crossfade < 0.0f) {
            break;
        }

        // Update audio using the physical faders (mute when paused)
        Audio_setVolumeA(playingA ? volumeA : 0.0f);
        Audio_setVolumeB(playingB ? volumeB : 0.0f);
        Audio_setCrossfade(crossfade);

        // Update playback speed from the two rotary encoders (0.50x to 1.50x)
        Audio_setSpeedA(Rotary_getSpeedA());
        Audio_setSpeedB(Rotary_getSpeedB());

        // Update the OLED less often than the buttons
        if (displayCounter == 0) {
            display_update("TRACK A", "TRACK B",
                (int)(volumeA * 100), (int)(volumeB * 100),
                playingA, playingB, (int)(crossfade * 100));
        }

        displayCounter = (displayCounter + 1) % 10;
        usleep(5000);
    }

    // Clean up everything
    Audio_cleanup();
    Rotary_cleanup();
    button_cleanup();
    display_close();
    fader_close();

    printf("DJ Mixer stopped.\n");
    return 0;
}