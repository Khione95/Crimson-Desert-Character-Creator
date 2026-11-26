#pragma once

#include "game.h"

// Character presets: a whole look in one of ten slots of a race and gender,
// which any of the three characters of that race and gender can load. Parts
// are kept by name (the characters' lists number them differently), with
// every other value as the barber has it: the plugin's own (Face and Body
// Shape, eye colour, height, head size, underwear) in the Barber edition's rows
// (game.h), so both editions share the slots. Files:
// <data folder>\presets\<race> <gender>\slot <n>.txt.
static const int PRESET_SLOTS = 10;

// Off, the Presets part is left out (the barber's tab, the editor's last tab);
// tools/barber_lists.py PRESETS goes with it.
static const bool PRESETS_ON = true;

void PresetsInit(const char* dataFolder);

// The look in a slot of the character's race and gender (as built).
bool PresetSave(int ch, int slot, const Appearance& look);

// A slot's look for this character: its parts as their own options; false if
// the slot is empty. Gender, race and the Presets rows are left out.
bool PresetLoad(int ch, int slot, Appearance* look, AppearanceMask* mask);

// Whether a slot of the character's race and gender holds a look.
bool PresetFilled(int ch, int slot);

// What a preset holds: every part and every value but gender, race and the Presets rows.
void PresetParts(AppearanceMask* mask);
