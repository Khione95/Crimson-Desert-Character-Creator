#pragma once

// Hide underwear, per character: the choice is IdentityHideUnderwear (identity.h),
// offered by the barber's Underwear part and the editor's Underwear tab.
void UnderwearInit();

// On the game's thread, for a hero's controller or preview copy: a change of the
// choice shows at once.
void UnderwearUpdate(uintptr_t controller, int ch, bool preview);

// The visibility controller the hook last saw building this controller's parts
// (a new one each time they are built), 0 if none yet (heels.cpp).
uintptr_t UnderwearVisibilityOf(uintptr_t controller);

// Armor hidden on G (the barber's Headgear On/Off, the editor's key): the
// headgear, then all armor, then everything shown again. Only while looked at,
// never kept. The parts' own hide and show, as the barber's (reason 3).
enum ArmorParts { ARMOR_ALL, ARMOR_HEADGEAR, ARMOR_REST };
bool ArmorPublish(uintptr_t visual, bool hide, int which);

// The editor (Anywhere): the step for a character (0 shown, 1 the headgear off,
// 2 all armor off), put on their own parts on the game's thread by ArmorUpdate.
void ArmorSetStep(int ch, int step);
void ArmorUpdate(uintptr_t controller, int ch, bool preview);

#if CC_BARBER
// The barber's G: its headgear state, followed by all armor (barbertabs.cpp).
void BarberArmorUpdate(uintptr_t controller, bool preview);
uintptr_t BarberVisualFor(uintptr_t controller);    // barbertabs.cpp
#endif
