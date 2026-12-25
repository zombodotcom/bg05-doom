/* Included first by every Doom source file (tools: ../doom/import_doom.py). */
#pragma once
#include "doom_names.h"         /* every Doom name gets a dm_ prefix, so none can clash with the firmware */
#include <stdint.h>

/* The engine's work area. Its linker script used to reserve this; here it is borrowed from the
 * heap when the game starts. Offsets are the ones the converted level was planned for. */
extern uint8_t *doom_ram;
#define DOOM_RAM_SIZE 45056u
#define __frame_start doom_ram
#define __ram_end     (doom_ram + DOOM_RAM_SIZE)
#define __frame_min   ((uint8_t *)8368)
#define __frame_max   ((uint8_t *)15208)
#define __core_size   ((uint8_t *)0)
#define __dmc_variant ((uint8_t *)3)

void snd_music(int v);          /* doom_sound.c: SND_OFF, SND_LOW, SND_HIGH */

/* D_PostEvent handles each event at once (i_dmc.c), without a linker option. */
#define __real_D_PostEvent dm_real_D_PostEvent
#define __wrap_D_PostEvent dm_post_event
#undef D_PostEvent
#ifdef DOOM_REAL_POST
#define D_PostEvent dm_real_D_PostEvent
#else
#define D_PostEvent dm_post_event
#endif
