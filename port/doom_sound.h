#pragma once
#include <stdint.h>
typedef struct { uint32_t off, n; } doom_snd_t;     /* place in doom_snd_data, samples (4 bits each) */
extern const doom_snd_t doom_snd[];
extern const int doom_snd_n;
extern const uint8_t doom_snd_data[];
