#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <pthread.h>
#include <alsa/asoundlib.h>

#include "audio.h"

#define SAMPLE_RATE 44100
#define CHANNELS 2
#define BUFFER_SIZE 4096
#define WAV_HEADER_SIZE 44

// Max stereo frames held in staging buffer (supports up to 1.5x speed + interpolation lookahead)
#define MAX_STAGING_FRAMES ((BUFFER_SIZE / CHANNELS) * 2 + 8)
#define MAX_STAGING_SAMPLES (MAX_STAGING_FRAMES * CHANNELS)


// ALSA & File handles
static snd_pcm_t *pcm_handle = NULL;
static FILE *fileA = NULL;
static FILE *fileB = NULL;

// Thread and control flags
static pthread_t audio_thread;
static volatile bool running = false;
static pthread_mutex_t audio_mutex = PTHREAD_MUTEX_INITIALIZER;

// State variables
static float volA = 1.0f; // 100% volume
static float volB = 1.0f; // 100% volume
static float crossfade = 0.5f; // 50/50 mix
static float speedA = 1.0f; // 100% normal playback speed
static float speedB = 1.0f; // 100% normal playback speed

// Staging buffers and fractional cursors for waveform stretching
static int16_t stagingA[MAX_STAGING_SAMPLES];
static size_t stagingFramesA = 0;
static double cursorA = 0.0;

static int16_t stagingB[MAX_STAGING_SAMPLES];
static size_t stagingFramesB = 0;
static double cursorB = 0.0;

// Helper function to clamp 32-bit sample sum into 16-bit signed PCM range
static inline int16_t clamp16(int32_t sample)
{
    if(sample > 32767) return 32767;
    if(sample < -32768) return -32768;
    return (int16_t)sample;
}

// Helper function to top up a deck's staging buffer and auto-loop on EOF
static void fillStagingBuffer(FILE *file, int16_t *staging, size_t *framesInBuf)
{
    while (*framesInBuf < MAX_STAGING_FRAMES)
    {
        size_t framesNeeded = MAX_STAGING_FRAMES - *framesInBuf;
        size_t samplesRead = fread(
            staging + (*framesInBuf * CHANNELS),
            sizeof(int16_t),
            framesNeeded * CHANNELS,
            file
        );
        *framesInBuf += samplesRead / CHANNELS;

        if (samplesRead < framesNeeded * CHANNELS)
        {
            fseek(file, WAV_HEADER_SIZE, SEEK_SET); // Auto loop track
            if (samplesRead == 0 && feof(file))
            {
                break;
            }
        }
    }
}


// Background thread
static void *audioThreadRoutine(void *arg)
{
    (void)arg;
    
    int16_t outBuff[BUFFER_SIZE];
    snd_pcm_uframes_t frames = BUFFER_SIZE / CHANNELS;

    while(running)
    {
        pthread_mutex_lock(&audio_mutex);

        // Top up raw source samples for Track A and Track B
        fillStagingBuffer(fileA, stagingA, &stagingFramesA);
        fillStagingBuffer(fileB, stagingB, &stagingFramesB);

        // Thread safe copy of mixing and speed parameters
        float currentVolA = volA;
        float currentVolB = volB;
        float currentCrossfade = crossfade;
        float currentSpeedA = speedA;
        float currentSpeedB = speedB;

        // Calculate channel multipliers using crossfade position
        // Crossfade = 0 trackA = 100% trackB = 0% | Crossfade = 1.0 trackA = 0% trackB = 100%
        float gainA = currentVolA * (1.0f - currentCrossfade);
        float gainB = currentVolB * currentCrossfade;

        // Resample (stretch/compress waveform) and mix PCM stereo frames
        for(snd_pcm_uframes_t f = 0; f < frames; f++)
        {
            // Track A linear interpolation
            size_t idxA = (size_t)cursorA;
            double fracA = cursorA - (double)idxA;
            int16_t leftA = 0, rightA = 0;

            if (idxA + 1 < stagingFramesA)
            {
                leftA  = (int16_t)(stagingA[idxA * 2]     + fracA * (stagingA[(idxA + 1) * 2]     - stagingA[idxA * 2]));
                rightA = (int16_t)(stagingA[idxA * 2 + 1] + fracA * (stagingA[(idxA + 1) * 2 + 1] - stagingA[idxA * 2 + 1]));
            }
            cursorA += currentSpeedA;

            // Track B linear interpolation
            size_t idxB = (size_t)cursorB;
            double fracB = cursorB - (double)idxB;
            int16_t leftB = 0, rightB = 0;

            if (idxB + 1 < stagingFramesB)
            {
                leftB  = (int16_t)(stagingB[idxB * 2]     + fracB * (stagingB[(idxB + 1) * 2]     - stagingB[idxB * 2]));
                rightB = (int16_t)(stagingB[idxB * 2 + 1] + fracB * (stagingB[(idxB + 1) * 2 + 1] - stagingB[idxB * 2 + 1]));
            }
            cursorB += currentSpeedB;

            // Apply gains and mix Left and Right channels
            int32_t sampleAL = (int32_t)(leftA * gainA);
            int32_t sampleBL = (int32_t)(leftB * gainB);
            outBuff[f * 2] = clamp16(sampleAL + sampleBL);

            int32_t sampleAR = (int32_t)(rightA * gainA);
            int32_t sampleBR = (int32_t)(rightB * gainB);
            outBuff[f * 2 + 1] = clamp16(sampleAR + sampleBR);
        }

        // Shift unplayed source frames to the front of Track A staging buffer
        size_t consumedA = (size_t)cursorA;
        if (consumedA > 0 && consumedA <= stagingFramesA)
        {
            size_t remainingA = stagingFramesA - consumedA;
            memmove(stagingA, stagingA + (consumedA * CHANNELS), remainingA * CHANNELS * sizeof(int16_t));
            stagingFramesA = remainingA;
            cursorA -= (double)consumedA;
        }

        // Shift unplayed source frames to the front of Track B staging buffer
        size_t consumedB = (size_t)cursorB;
        if (consumedB > 0 && consumedB <= stagingFramesB)
        {
            size_t remainingB = stagingFramesB - consumedB;
            memmove(stagingB, stagingB + (consumedB * CHANNELS), remainingB * CHANNELS * sizeof(int16_t));
            stagingFramesB = remainingB;
            cursorB -= (double)consumedB;
        }

        pthread_mutex_unlock(&audio_mutex);

        // Write mixed frames to ALSA PCM hardware
        snd_pcm_sframes_t written = snd_pcm_writei(pcm_handle, outBuff, frames);

        if(written < 0)
        {
            written = snd_pcm_recover(pcm_handle, written, 0); // recover from underruns
        }

    }
    return NULL;
}

bool Audio_init(const char *trackA, const char *trackB)
{
    fileA = fopen(trackA, "rb");
    fileB = fopen(trackB, "rb");

    if(!fileA || !fileB)
    {
        perror("AUDIO INIT ERROR: Failed to open one or both .wav files");
        if(fileA) fclose(fileA);
        if(fileB) fclose(fileB);
        return false;
    }

    // Skip WAV headers and reset staging cursors
    fseek(fileA, WAV_HEADER_SIZE, SEEK_SET);
    fseek(fileB, WAV_HEADER_SIZE, SEEK_SET);
    stagingFramesA = 0;
    cursorA = 0.0;
    stagingFramesB = 0;
    cursorB = 0.0;

    // Open ALSA playback handle
    int err = snd_pcm_open(&pcm_handle, "default", SND_PCM_STREAM_PLAYBACK,0);
    if (err < 0)
    {
        fprintf(stderr, "AUDIO INIT ERROR: ALSA open error %s\n", snd_strerror(err));
        fclose(fileA);
        fclose(fileB);
        return false;
    }

    // Configure for 44.1 kHz, 16-bit Stereo
    err = snd_pcm_set_params(pcm_handle, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, CHANNELS, SAMPLE_RATE, 1, 500000);
    
    if(err < 0)
    {
        fprintf(stderr, "AUDIO INIT ERROR: ALSA parameter error: %s\n", snd_strerror(err));
        snd_pcm_close(pcm_handle);
        fclose(fileA);
        fclose(fileB);
        return false;
    }

    // Start background thread
    running = true;
    if(pthread_create(&audio_thread, NULL, audioThreadRoutine, NULL) != 0)
    {
        perror("AUDIO INIT ERROR: Failed to create audio thread\n");
        running = false;
        snd_pcm_close(pcm_handle);
        fclose(fileA);
        fclose(fileB);
        return false;
    }
    printf("Audio Engine Started Successfully.\n");
    return true;
}

void Audio_cleanup(void)
{
    if(!running) return;

    running = false;
    pthread_join(audio_thread, NULL);

    if(pcm_handle)
    {
        snd_pcm_drain(pcm_handle);
        snd_pcm_close(pcm_handle);
        pcm_handle = NULL;
    }

    if (fileA) fclose(fileA);
    if (fileB) fclose(fileB);

    printf("Audio Engine Cleaned Up.\n");

}



void Audio_setVolumeA(float vol)
{
    pthread_mutex_lock(&audio_mutex);
    volA = (vol < 0.0f) ? 0.0f : (vol > 1.0f) ? 1.0f : vol;
    pthread_mutex_unlock(&audio_mutex);
}

void Audio_setVolumeB(float vol)
{
    pthread_mutex_lock(&audio_mutex);
    volB = (vol < 0.0f) ? 0.0f : (vol > 1.0f) ? 1.0f : vol;
    pthread_mutex_unlock(&audio_mutex);
}

float Audio_getVolumeA(void) { return volA; }
float Audio_getVolumeB(void) { return volB; }


// CROSSFADE FUNCTIONS
void Audio_setCrossfade(float mix)
{
    pthread_mutex_lock(&audio_mutex);
    crossfade = (mix < 0.0f) ? 0.0f : (mix > 1.0f) ? 1.0f : mix;
    pthread_mutex_unlock(&audio_mutex);
}

float Audio_getCrossfade(void) { return crossfade; }


// SPEED (WAVEFORM STRETCHING) FUNCTIONS
void Audio_setSpeedA(float speed)
{
    pthread_mutex_lock(&audio_mutex);
    speedA = (speed < 0.50f) ? 0.50f : (speed > 1.50f) ? 1.50f : speed;
    pthread_mutex_unlock(&audio_mutex);
}

void Audio_setSpeedB(float speed)
{
    pthread_mutex_lock(&audio_mutex);
    speedB = (speed < 0.50f) ? 0.50f : (speed > 1.50f) ? 1.50f : speed;
    pthread_mutex_unlock(&audio_mutex);
}

float Audio_getSpeedA(void) { return speedA; }
float Audio_getSpeedB(void) { return speedB; }



bool Audio_setTrackA(const char *filepath) {
    // Open and validate the new .wav file before locking the mutex
    FILE *newFile = fopen(filepath, "rb");
    if (!newFile) {
        perror("Failed to open new Track A");
        return false; // Leave the currently playing track untouched
    }

    // 16-bit PCM audio samples instead of metadata noise
    fseek(newFile, WAV_HEADER_SIZE, SEEK_SET);

    // Pause access to current TrackA by locking the mutex
    pthread_mutex_lock(&audio_mutex);

    // Make the file swap and reset staging buffer
    if (fileA) fclose(fileA);
    fileA = newFile;
    stagingFramesA = 0;
    cursorA = 0.0;

    // Release the lock
    pthread_mutex_unlock(&audio_mutex);

    return true;
}

// Exact Sample Logic as A

bool Audio_setTrackB(const char *filepath)
{
    FILE *newFile = fopen(filepath, "rb");
    if (!newFile) {
        perror("Failed to open new Track B");
        return false;
    }
    fseek(newFile, WAV_HEADER_SIZE, SEEK_SET);

    pthread_mutex_lock(&audio_mutex);
    if (fileB) fclose(fileB);
    fileB = newFile;
    stagingFramesB = 0;
    cursorB = 0.0;
    pthread_mutex_unlock(&audio_mutex);
    return true;
}














// DEBUG PLAY 1 TRACK
int playSingleWAV(const char *filename)
{
    FILE *file = fopen(filename, "rb");

    // Validate file
    if(!file)
    {
        perror("ERROR: Failed to open WAV file");
        return -1;
    }

    //Skip 44-byte WAV header to get raw PCM samples
    fseek(file, 44, SEEK_SET);

    snd_pcm_t *handle;
    int err;

    // Attempt to open default ALSA audio device
    if((err = snd_pcm_open(&handle, "default", SND_PCM_STREAM_PLAYBACK, 0)))
    {
        fprintf(stderr, "ALSA open error: %s\n", snd_strerror(err));
        fclose(file);
        return -1;
    }

    //Configure parameters: 16-bit stereo PCM @ 44.1 kHz
    if((err = snd_pcm_set_params(handle, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED, CHANNELS, SAMPLE_RATE, 1, 500000)) < 0)
    {
        fprintf(stderr, "ALSA parameter error: %s\n", snd_strerror(err));
        snd_pcm_close(handle);
        fclose(file);
        return -1;
    }

    short buffer[BUFFER_SIZE];
    size_t bytesRead;

    printf("Now Playing %s...\n", filename);

    // Read raw PCM audio and send to ALSA buffer
    while((bytesRead = fread(buffer, sizeof(short), BUFFER_SIZE, file)) > 0)
    {
        // Calculate number of frames
        snd_pcm_uframes_t frames = bytesRead / CHANNELS; 

        snd_pcm_sframes_t written = snd_pcm_writei(handle, buffer, frames);
        
        // Recover if potential buffer overrun
        if(written < 0)
        {
            written = snd_pcm_recover(handle, written, 0);
        }
        // Check if recovery was unsuccesful
        if(written < 0)
        {
            fprintf(stderr, "ALSA write error: %s\n", snd_strerror(written));
            break;
        }
    }

    // Cleanup
    snd_pcm_drain(handle);
    snd_pcm_close(handle);
    fclose(file);

    printf("Playback finished.\n");
    return 0;
}