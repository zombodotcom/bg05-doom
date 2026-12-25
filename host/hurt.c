/* Test helper with the engine's headers: hurts or kills the player. */
#include "doomdef.h"
#include "doomstat.h"
#include "p_local.h"
void dm_doom_test_hurt(int n) { P_DamageMobj(players[consoleplayer].mo, NULL, NULL, n); }
