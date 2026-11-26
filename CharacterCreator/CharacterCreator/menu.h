#pragma once

#include <stdint.h>

#include <string>

#include "overlay.h"

// The editor panel. MenuDraw runs on the render thread, MenuKey on the game
// window's thread, MenuToggle on the plugin thread.

void MenuInit(const char* folder);

// The slot 5 option that shows the same head as head option `head`, or -1.
int MenuHeadDetails(int ch, int head);

// A head to swap to for a moment so the eye files are read again, or -1: the
// spare of its kind made the same head with other eye files (headspare.h,
// its files written: not on the game's thread), else another head.
int MenuAwayHead(int ch, int head);

// A slot's option as its part's name, "" if unknown; and back, for any of the
// three characters (their lists number the same parts differently), -1 if none.
std::string MenuMeshName(int ch, int slot, int option);
int MenuMeshOption(int ch, int slot, const std::string& mesh);

// The options of a slot that fit what the character was built as, in order;
// their count.
int MenuFittingOptions(int ch, int slot, uint8_t* out, int room);

// Whether a slot's option suits what the character was built as. Always, for a
// character built as themselves.
bool MenuOptionFits(int ch, int slot, int option);

// The game version is not supported: the editor only shows a notice.
void MenuSetUnsupported();

// Opens the editor for a character (F6 Kliff, F7 Damiane, F8 Oongka), or
// closes it (keeping the changes) if it is already open for them. Opening it
// for another character while it is open switches to them.
void MenuToggle(int ch);

// Closes the editor, keeping what was changed (it could not be drawn).
void MenuCloseKeeping();

void MenuDraw(const OverlayDrawContext& ctx);
void MenuKey(int vk);

// Call regularly: keeps body, head and hair fitting each character's loaded
// race and gender.
void MenuPoll();

// The look as the game is about to build it (its lists as the save gave them): the
// mesh options FitCharacter would change afterwards - a woman's beard, a head, body or
// hair that does not fit the character's gender and race, slot 5 - changed in `look`
// at once. counts: the options each slot's list has. Returns a bit per changed slot.
unsigned MenuFitBeforeBuild(int ch, struct Appearance* look, const uint32_t* counts);
