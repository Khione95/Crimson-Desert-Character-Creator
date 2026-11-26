#pragma once

#include <stdint.h>

// Heel fix: a woman's heeled boots keep her feet on the ground. The game keeps
// the heel offsets with the character's parts (skeleton modifiers) and builds
// them again when a flag on the parts is set (it does so itself when a part
// with modifiers is shown or hidden). A moment after the character's parts are
// built (a load, the barber, a change of clothes) CC sets that flag, so the
// offsets are built for her body as it is then. The idea is AerowynX's, from
// Heroine of Pywel ("her heel offsets are rebuilt after every load").
// [Fixes] HeelFix = 0 in CharacterCreator.ini turns it off.

// Checks the game build (the functions at their known places).
void HeelsInit();

// On the game's thread, for a hero's controller or preview copy.
void HeelsUpdate(uintptr_t controller, int ch, bool preview, unsigned long now);
