#include "pch.h"
#include "presets.h"
#include "identity.h"
#include "log.h"
#include "menu.h"

#include <stdio.h>
#include <string.h>

#include <string>

static std::string g_folder;

static const char* const RACE_WORDS[] = { "human", "orc", "dwarf", "goblin" };

void PresetsInit(const char* dataFolder)
{
    g_folder = std::string(dataFolder) + "\\presets";
}

// The folder of the character's race and gender as built (the parts on them
// fit that skeleton; a new choice counts after the restart), or as chosen.
static std::string FolderOf(int ch)
{
    int gender = 0, race = 0;

    if (!IdentityLoaded(ch, &gender, &race))
        IdentityChosen(ch, &gender, &race);
    const char* raceWord = race >= 0 && race < 4 ? RACE_WORDS[race] : "human";
    return g_folder + "\\" + raceWord + (gender == GENDER_FEMALE ? " woman" : " man");
}

static std::string FileOf(int ch, int slot)
{
    char name[32];
    sprintf_s(name, "\\slot %d.txt", slot);
    return FolderOf(ch) + name;
}

// Rows that are not part of a look: what chooses the folder, and the Presets lists.
static bool Kept(int row)
{
    return row != BARBER_GENDER_ROW && row != BARBER_RACE_ROW && row != BARBER_PRESET_SAVE_ROW && row != BARBER_PRESET_LOAD_ROW;
}

bool PresetFilled(int ch, int slot)
{
    return !g_folder.empty() && slot >= 1 && slot <= PRESET_SLOTS && GetFileAttributesA(FileOf(ch, slot).c_str()) != INVALID_FILE_ATTRIBUTES;
}

void PresetParts(AppearanceMask* mask)
{
    *mask = {};

    for (int row = 0; row < DECORATION_COUNT; ++row)
        mask->decoration[row] = Kept(row);

    for (int s = 0; s < MESH_SLOT_COUNT; ++s)
        mask->mesh[s] = true;
}

bool PresetSave(int ch, int slot, const Appearance& look)
{
    if (g_folder.empty() || slot < 1 || slot > PRESET_SLOTS)
        return false;

    CreateDirectoryA(g_folder.c_str(), NULL);
    CreateDirectoryA(FolderOf(ch).c_str(), NULL);
    std::string path = FileOf(ch, slot);
    FILE* f = NULL;

    if (fopen_s(&f, path.c_str(), "w") != 0 || !f)
    {
        Log("presets: %s could not be written", path.c_str());
        return false;
    }

    fprintf(f, "# Character Creator preset, saved from %S\n", CHARACTER_NAMES[ch]);
    int meshes = 0;

    for (int s = 0; s < MESH_SLOT_COUNT; ++s)
    {
        if (look.mesh[s] == MESH_NONE)
        {
            fprintf(f, "mesh %d -\n", s);
            continue;
        }

        std::string name = MenuMeshName(ch, s, look.mesh[s]);

        if (!name.empty())
        {
            fprintf(f, "mesh %d %s\n", s, name.c_str());
            ++meshes;
        }
    }

    for (int row = 0; row < DECORATION_COUNT; ++row)
        if (Kept(row))
            fprintf(f, "row %d %u\n", row, look.decoration[row]);

    fclose(f);
    Log("presets: %S's look saved in %s (%d parts)", CHARACTER_NAMES[ch], path.c_str(), meshes);
    return true;
}

bool PresetLoad(int ch, int slot, Appearance* look, AppearanceMask* mask)
{
    *look = {};
    *mask = {};

    if (g_folder.empty() || slot < 1 || slot > PRESET_SLOTS)
        return false;

    std::string path = FileOf(ch, slot);
    FILE* f = NULL;

    if (fopen_s(&f, path.c_str(), "r") != 0 || !f)
    {
        Log("presets: slot %d of %S's race and gender is empty (%s)", slot, CHARACTER_NAMES[ch], path.c_str());
        return false;
    }

    char line[512];
    int meshes = 0, missing = 0;

    while (fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;
        int a = 0;
        unsigned b = 0;
        char name[400] = "";

        if (sscanf_s(line, "row %d %u", &a, &b) == 2)
        {
            if (a >= 0 && a < DECORATION_COUNT && Kept(a) && b < 256)
            {
                look->decoration[a] = (uint8_t)b;
                mask->decoration[a] = true;
            }
        }
        else if (sscanf_s(line, "mesh %d %399s", &a, name, (unsigned)sizeof(name)) == 2 && a >= 0 && a < MESH_SLOT_COUNT)
        {
            int option = strcmp(name, "-") == 0 ? MESH_NONE : MenuMeshOption(ch, a, name);

            if (option < 0)
            {
                ++missing;
                continue;
            }

            look->mesh[a] = (uint8_t)option;
            mask->mesh[a] = true;
            meshes += option != MESH_NONE;
        }
    }

    fclose(f);

    // The Face Details rows hold option numbers, which the characters' lists
    // differ in: made again from the head and slot 5, as this character has
    // them (left out if this character's lists lack one).
    bool parts = mask->mesh[MESH_HEAD] && mask->mesh[MESH_WHISKERS];
    int head = look->mesh[MESH_HEAD], details = look->mesh[MESH_WHISKERS];
    bool own = !parts || head == MESH_NONE || details == MESH_NONE || details == MenuHeadDetails(ch, head);
    look->decoration[BARBER_DETAILS_ROW] = own ? 0 : (uint8_t)(details + 1);
    look->decoration[BARBER_DETAILS_HEAD_ROW] = own ? 0 : (uint8_t)(head + 1);
    mask->decoration[BARBER_DETAILS_ROW] = mask->decoration[BARBER_DETAILS_HEAD_ROW] = parts;

    Log("presets: slot %d loaded for %S (%d parts%s)", slot, CHARACTER_NAMES[ch], meshes, missing ? ", some not in their list" : "");
    return true;
}
