#include <PR/ultratypes.h>
#include <stdio.h>
#include <SDL.h>
#include "platform.h"
#include "config.h"
#include "audio.h"
#include "system.h"

static SDL_AudioDeviceID dev;
static SDL_AudioStream *gResampler = NULL;
static s32 devFreq = 22020;
static const s16 *nextBuf;
static u32 nextSize = 0;

static s32 bufferSize = 1024;
static s32 queueLimit = 8192;

s32 audioInit(void)
{
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
		sysLogPrintf(LOG_ERROR, "SDL audio init error: %s", SDL_GetError());
		return -1;
	}

	SDL_AudioSpec want, have;
	SDL_zero(want);
	want.freq = 48000;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = (bufferSize < 128) ? 128 : (u16)bufferSize;
	want.callback = NULL;

	nextBuf = NULL;

	dev = SDL_OpenAudioDevice(NULL, 0, &want, &have,
			SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
	if (dev == 0) {
		sysLogPrintf(LOG_ERROR, "SDL_OpenAudio error: %s", SDL_GetError());
		return -1;
	}

	devFreq = (have.freq > 0) ? have.freq : 48000;

	if (devFreq != 22020 || have.format != AUDIO_S16SYS || have.channels != 2) {
		gResampler = SDL_NewAudioStream(AUDIO_S16SYS, 2, 22020,
				have.format, have.channels, devFreq);
		if (!gResampler) {
			sysLogPrintf(LOG_ERROR, "SDL_NewAudioStream error: %s", SDL_GetError());
			SDL_CloseAudioDevice(dev);
			dev = 0;
			return -1;
		}
	}

	SDL_PauseAudioDevice(dev, 0);

	return 0;
}

s32 audioGetBytesBuffered(void)
{
	if (!dev) {
		return 0;
	}
	u32 queued = SDL_GetQueuedAudioSize(dev);
	if (devFreq != 22020 && devFreq > 0) {
		queued = (u32)(((u64)queued * 22020) / (u64)devFreq) & ~3u;
	}
	return (s32)queued;
}

s32 audioGetSamplesBuffered(void)
{
	return audioGetBytesBuffered() / 4;
}

void audioSetNextBuffer(const s16 *buf, u32 len)
{
	nextBuf = buf;
	nextSize = len;
}

void audioEndFrame(void)
{
	if (nextBuf && nextSize) {
		if (audioGetSamplesBuffered() < queueLimit) {
			if (gResampler) {
				if (SDL_AudioStreamPut(gResampler, nextBuf, (int)nextSize) == 0) {
					u8 outBuf[4096];
					int avail;
					while ((avail = SDL_AudioStreamAvailable(gResampler)) > 0) {
						int chunk = avail > (int)sizeof(outBuf) ? (int)sizeof(outBuf) : avail;
						int got = SDL_AudioStreamGet(gResampler, outBuf, chunk);
						if (got <= 0) {
							break;
						}
						SDL_QueueAudio(dev, outBuf, (u32)got);
					}
				}
			} else {
				SDL_QueueAudio(dev, nextBuf, nextSize);
			}
		}
		nextBuf = NULL;
		nextSize = 0;
	}
}

PD_CONSTRUCTOR static void audioConfigInit(void)
{
	configRegisterInt("Audio.BufferSize", &bufferSize, 0, 1 * 1024 * 1024);
	configRegisterInt("Audio.QueueLimit", &queueLimit, 0, 1 * 1024 * 1024);
}
