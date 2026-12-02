/*
 * Audio output: the mixer's PCM frames to NDSP (native unit, libctru).
 *
 * The game's sound engine (src/m4a.c, src/sound_mixer.c, src/music_player.c,
 * src/platform/cgb_audio.c, from patch 0003) mixes one frame per VBlank: 701
 * interleaved stereo samples at 42060 Hz, as 32-bit values with 1 << 23 to full
 * scale. This file only queues them: convert each frame to 16-bit stereo, hand
 * it to NDSP, and keep the queue from running dry or running away.
 *
 * The mixer's output rate is 701 x the console's real refresh, while NDSP plays
 * at the rate it is given, and the two never match exactly. Rather than let the
 * queue drain and click every few seconds, the playback rate is nudged by
 * fractions of a percent towards the queue depth wanted: inaudible, and it
 * never needs a resync.
 *
 * NDSP needs the DSP firmware (sdmc:/3ds/dspfirm.cdc, dumped from the console).
 * Without it, or without NDSP in an emulator, the game runs silent.
 *
 * Adapted from Emerald 3DS's 3ds_port/src/3ds_audio.c (Zallax and
 * contributors, https://github.com/ZallaxDev/emerald-3ds, CC BY-NC-SA 4.0).
 * Changes: the mixer runs in the game's VBlank as on the GBA (no worker thread
 * or DSP-clocked mixing yet); statistics and the PCM dump left out.
 */

#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "3ds_platform.h"

/* 701 x 60: what the mixer produces per second at 60 frames. */
#define AUDIO_SAMPLE_RATE  42060
/* Eight frames is 133 ms of headroom; TARGET_DEPTH is where the queue sits. */
#define AUDIO_BUFFERS      8
#define AUDIO_TARGET_DEPTH 3
/* 701 today; the rest is headroom in case the game changes its sound mode. */
#define AUDIO_MAX_FRAMES   1024
/* Per queued buffer away from the target, as a fraction of the sample rate. */
#define AUDIO_TRIM         0.0025f
#define AUDIO_TRIM_MAX     0.0100f

static ndspWaveBuf sWave[AUDIO_BUFFERS];
static int16_t *sSamples;
static unsigned sNext;
static float sRate;
static bool sReady;

bool CtrAudio_Init(void)
{
    Result rc;
    float mix[12];

    if (sReady)
        return true;
    rc = ndspInit();
    if (R_FAILED(rc))
    {
        printf("ndspInit failed (%08lX):\nno DSP firmware, sound is off\n", (unsigned long)rc);
        return false;
    }
    sSamples = linearAlloc(AUDIO_BUFFERS * AUDIO_MAX_FRAMES * 2 * sizeof(int16_t));
    if (sSamples == NULL)
    {
        printf("no linear memory for audio\n");
        ndspExit();
        return false;
    }
    memset(sSamples, 0, AUDIO_BUFFERS * AUDIO_MAX_FRAMES * 2 * sizeof(int16_t));

    sRate = (float)AUDIO_SAMPLE_RATE;
    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, sRate);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    memset(mix, 0, sizeof(mix));
    mix[0] = 1.0f; /* front left */
    mix[1] = 1.0f; /* front right */
    ndspChnSetMix(0, mix);

    memset(sWave, 0, sizeof(sWave));
    for (unsigned i = 0; i < AUDIO_BUFFERS; i++)
        sWave[i].status = NDSP_WBUF_DONE;
    sNext = 0;
    sReady = true;
    printf("NDSP ready: stereo %d Hz\n", AUDIO_SAMPLE_RATE);
    return true;
}

void CtrAudio_Shutdown(void)
{
    if (!sReady)
        return;
    sReady = false;
    ndspChnWaveBufClear(0);
    ndspExit();
    linearFree(sSamples);
    sSamples = NULL;
}

static unsigned QueuedBuffers(void)
{
    unsigned queued = 0;

    for (unsigned i = 0; i < AUDIO_BUFFERS; i++)
    {
        if (sWave[i].status == NDSP_WBUF_QUEUED || sWave[i].status == NDSP_WBUF_PLAYING)
            queued++;
    }
    return queued;
}

/* One buffer of error is a quarter of a percent, about four cents of pitch:
 * below what anyone can hear, and enough to absorb the refresh-rate mismatch
 * and the occasional slow frame. */
static void CorrectDrift(unsigned queued)
{
    float trim = ((float)queued - (float)AUDIO_TARGET_DEPTH) * AUDIO_TRIM;
    float rate;

    if (trim > AUDIO_TRIM_MAX)
        trim = AUDIO_TRIM_MAX;
    else if (trim < -AUDIO_TRIM_MAX)
        trim = -AUDIO_TRIM_MAX;
    rate = (float)AUDIO_SAMPLE_RATE * (1.0f + trim);
    if (rate != sRate)
    {
        sRate = rate;
        ndspChnSetRate(0, rate);
    }
}

void CtrAudio_Queue(const int32_t *interleaved, int frames)
{
    ndspWaveBuf *buf;
    int16_t *out;
    unsigned queued;

    if (!sReady || interleaved == NULL || frames <= 0)
        return;
    if (frames > AUDIO_MAX_FRAMES)
        frames = AUDIO_MAX_FRAMES;

    queued = QueuedBuffers();
    buf = &sWave[sNext];
    if (buf->status != NDSP_WBUF_DONE && buf->status != NDSP_WBUF_FREE)
    {
        /* Every buffer is still pending: the game is ahead of the DSP. Drop
         * this frame rather than overwrite audio about to play. */
        CorrectDrift(queued);
        return;
    }

    out = sSamples + (size_t)sNext * AUDIO_MAX_FRAMES * 2;
    for (int i = 0; i < frames * 2; i++)
    {
        /* 1 << 23 is full scale: 8 bits below the 16 the DSP plays, rounded. */
        int32_t sample = (interleaved[i] + 128) >> 8;

        if (sample > 32767)
            sample = 32767;
        else if (sample < -32768)
            sample = -32768;
        out[i] = (int16_t)sample;
    }
    DSP_FlushDataCache(out, (size_t)frames * 2 * sizeof(int16_t));

    memset(buf, 0, sizeof(*buf));
    buf->data_vaddr = out;
    buf->nsamples = (u32)frames;
    ndspChnWaveBufAdd(0, buf);
    sNext = (sNext + 1) % AUDIO_BUFFERS;
    CorrectDrift(queued + 1);
}
