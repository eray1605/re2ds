// The DS sound driver and clock as reverb.c needs them, for the host tests.
#pragma once
#include <stdint.h>
typedef uint64_t u64;
#ifndef TICK_FREQ
#define TICK_FREQ 523656
#endif
static u64 host_ticks = 1000, host_started;
static inline u64 tickGetCount(void) { return host_ticks; }
#ifndef HOST_SOUND_COMMANDS
typedef int SoundFmt;
typedef enum { SoundMode_Manual, SoundMode_Repeat, SoundMode_OneShot } SoundMode;
static void soundPreparePcm(unsigned ch, unsigned vol, unsigned pan, unsigned timer, SoundMode mode, SoundFmt fmt,
                            const void *sad, unsigned pnt, unsigned len)
{
    (void)ch; (void)vol; (void)pan; (void)timer; (void)mode; (void)fmt; (void)sad; (void)pnt; (void)len;
}
#endif
#define SoundFmt_Pcm16 1
static void soundStart(uint32_t mask) { (void)mask; }
static void soundSynchronize(void) { host_started = host_ticks; }
static void soundChSetPan(unsigned ch, unsigned pan) { (void)ch; (void)pan; }
