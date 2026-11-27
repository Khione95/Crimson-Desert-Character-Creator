#pragma once

#include <stddef.h>
#include <stdint.h>

// The game's character table (CharacterInfoManager). Every character has a
// parsed entry; the player is entry 0 ("Kliff"). A few fields decide the
// skeleton, animations and appearance the character is built with - the same
// fields Female Animations.field.json changes. By the game's names, with their
// places on build 6B07E5E9 (CharTableFieldOffset finds them in the game's reader;
// the game update of 2026-11-26 moved them by 2 bytes, before it +0x7C, +0x7A,
// +0x8E, +0x88, +0x80, +0x94):
//
//   +0x7A  u16  _upperActionChartPackageGroupName   ("appearance")
//   +0x78  u16  _lowerActionChartPackageGroupName   ("prefab")
//   +0x8C  u16  _characterGamePlayDataName          ("skeleton")
//   +0x86  u16  _skeletonName                       ("lookup24")
//   +0x7E  u16  _skeletonVariationName              ("lookup25")
//   +0x92  u16  _playerIndex                        ("f36")
//   +0xE0  u32  _defaultActionActionIndex           ("action")
//
// (Told by the values: Kliff 8, 7, 12, 11, 9, player index 1, action 0; Damian
// 21, 20, 25, 24, 22, player index 2, action 0x4CB714A1.)
//
// Changing them takes effect when the character is next built (loading a save).

struct CharacterFields
{
    uint16_t appearance, prefab, skeleton, lookup24, lookup25, f36;
    uint32_t action;
};

enum CharField
{
    CF_UPPER_CHART, CF_LOWER_CHART, CF_GAMEPLAY_DATA, CF_SKELETON, CF_SKELETON_VARIATION, CF_PLAYER_INDEX,
    CF_DEFAULT_ACTION, CF_TRIBE, CF_TRIBE_GENDER, CF_COUNT
};

// The field's place in an entry (found in the game's code once; the known build's
// place if not found there), 0 if not known.
size_t CharTableFieldOffset(int field);

// True once the game has loaded the table (cheap; reads the game's pointer).
bool CharTableAvailable();

// Identifies the table the game currently uses; changes if it is rebuilt.
uintptr_t CharTableInstance();

// The manager's list of entries: replaced while the game starts.
uintptr_t CharTableList();

// Finds the table, falling back to a slow memory search if the game's
// pointer is not where this game version keeps it.
bool CharTableFind();

int CharTableIndexOf(const char* name);
bool CharTableReadRaw(int index, size_t offset, void* out, size_t size);
bool CharTableWriteRaw(int index, size_t offset, const void* data, size_t size);

// Since the game update of 2026-11-26 the game makes an entry only when it is asked
// for and lets it go again 30 s after it was last asked for: CharTableEntry asks the
// game's lookup (the entry stays 30 s), and the hook calls onLoaded(index, entry)
// for every entry the game makes (on the game's thread, inside its lookup).
typedef void (*CharTableLoadedFn)(int index, uintptr_t entry);
void CharTableHookLoader(CharTableLoadedFn onLoaded);
bool CharTableWriteEntry(uintptr_t entry, size_t offset, const void* data, size_t size);

int CharTableCount();
uintptr_t CharTableEntry(int index);     // address of an entry, 0 if unknown
bool CharTableName(int index, char* out, size_t size);
bool CharTableRead(int index, CharacterFields* out);
bool CharTableWrite(int index, const CharacterFields& fields);
