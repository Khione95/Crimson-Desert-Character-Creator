#include "pch.h"
#include "camera.h"
#include "addresses.h"
#include "identity.h"
#include "log.h"
#include "switches.h"
#include "MinHook.h"

#include <stdint.h>
#include <string.h>

// The game's camera settings, one after another in its data (the sliders of
// Accessibility, 0-100): distance = 0.5 + slider / 100 (a multiplier),
// vertical and horizontal offset = slider / 50. Larger horizontal values put
// the character further left.
static const size_t VERTICAL_OFFSET = 0xA0, HORIZONTAL_OFFSET = 0xF0;

struct View
{
    float distance, vertical, horizontal;
};

// Tuned in game on a human man, Oongka and Damiane: the game already fits its
// camera to the character's size, only women need it a little lower.
static const View BODY[2] = { { 0.6f, -0.4f, 1.5f }, { 0.6f, -0.6f, 1.5f } };   // man, woman
static const View FACE[2] = { { 0.16f, 0.0f, 0.4f }, { 0.16f, -0.2f, 0.4f } };

static volatile LONG g_open = 0;
static bool g_face = false;
static int g_woman = 0;
static float g_saved[3];
static bool g_savedValid = false;

static float* Setting(size_t offset)
{
    uintptr_t base = AddressOf(ADDR_CAMERASETTINGS);
    return base ? (float*)(base + offset) : NULL;
}

static bool SettingsUsable()
{
    return Setting(0) && !PartDisabled("camera");
}

static void ApplyView(const View& v)
{
    if (!SettingsUsable())
        return;

    __try
    {
        *Setting(0) = v.distance;
        *Setting(VERTICAL_OFFSET) = v.vertical;
        *Setting(HORIZONTAL_OFFSET) = v.horizontal;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static const View& CurrentView()
{
    return g_face ? FACE[g_woman] : BODY[g_woman];
}

void CameraMenuOpened(int ch)
{
    if (!SettingsUsable())
        return;

    __try
    {
        // Saved only when the editor was closed before (switching characters
        // closes and opens it again).
        if (!g_savedValid)
        {
            g_saved[0] = *Setting(0);
            g_saved[1] = *Setting(VERTICAL_OFFSET);
            g_saved[2] = *Setting(HORIZONTAL_OFFSET);
            g_savedValid = true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return;
    }

    int gender = 0, race = 0;
    g_woman = IdentityLoaded(ch, &gender, &race) && gender == GENDER_FEMALE ? 1 : 0;
    InterlockedExchange(&g_open, 1);
    ApplyView(CurrentView());
}

void CameraMenuClosed()
{
    InterlockedExchange(&g_open, 0);

    if (!g_savedValid || !SettingsUsable())
        return;

    __try
    {
        *Setting(0) = g_saved[0];
        *Setting(VERTICAL_OFFSET) = g_saved[1];
        *Setting(HORIZONTAL_OFFSET) = g_saved[2];
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    g_savedValid = false;
}

void CameraToggleView()
{
    if (!g_open)
        return;

    g_face = !g_face;
    ApplyView(CurrentView());
}

// ---------------------------------------------------------------------------
// The camera's height on the character
// ---------------------------------------------------------------------------

struct PivotEntry
{
    uint32_t character;     // the character's key
    float ratio;
};

struct PivotTable
{
    PivotEntry* entries;
    uint32_t count, capacity;
};

// The game's parser: the iterator's first field is the <PivotHeight> element.
typedef bool(__fastcall* PivotParseFn)(void** element, PivotTable* table);

static const BYTE PIVOT_PARSE_PROLOGUE[] = { 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08 };
static const char PIVOT_DAMIANE[] = "Damian";

static PivotParseFn g_originalPivotParse = NULL;

// The entries, not the table they were read into: the game moves them to its
// own table afterwards and the one it read into is left empty.
static PivotEntry* volatile g_pivotEntries = NULL;
static uint32_t g_pivotCount = 0;
static uint32_t g_pivotKey[CHARACTER_COUNT];
static float g_womanRatio = 0;
static float g_pivotWritten[CHARACTER_COUNT];

// The value of the element's CharacterKey attribute (an attribute: +0x00 name,
// +0x08 value, +0x10 the name's length, +0x38 the next; the element's first is
// at +0x48).
static char* PivotCharacterName(void** element)
{
    static const char KEY[] = "CharacterKey";
    uintptr_t attribute = *(uintptr_t*)((uintptr_t)*element + 0x48);

    for (; attribute; attribute = *(uintptr_t*)(attribute + 0x38))
    {
        const char* name = *(const char**)attribute;

        if (name && *(size_t*)(attribute + 0x10) == sizeof(KEY) - 1 && memcmp(name, KEY, sizeof(KEY) - 1) == 0)
            return *(char**)(attribute + 0x08);
    }

    return NULL;
}

// Read for another character, with the name changed for that moment: the entry
// is the game's own, in the game's own table.
static bool ParsePivotFor(void** element, PivotTable* table, char* name, const char* other, int ch)
{
    strcpy_s(name, sizeof(PIVOT_DAMIANE), other);
    uint32_t before = table->count;
    bool parsed = g_originalPivotParse(element, table) && table->count == before + 1;

    if (parsed)
        g_pivotKey[ch] = table->entries[before].character;

    return parsed;
}

static void AddPivotEntries(void** element, PivotTable* table)
{
    __try
    {
        char* name = PivotCharacterName(element);

        if (!name || strcmp(name, PIVOT_DAMIANE) != 0 || !table->count)
            return;

        // Only the camera presets read as the game starts: another table with
        // Damiane's entry (a player's game crashed gifting to a vendor, and
        // blamed the camera height) is left as the game has it.
        if (g_pivotEntries)
        {
            static volatile LONG s_logged = 0;

            if (!InterlockedExchange(&s_logged, 1))
                Log("camera height: another camera table with Damiane's entry (%u entries) - left as it is", table->count);

            return;
        }

        g_pivotKey[CHAR_DAMIANE] = table->entries[table->count - 1].character;
        g_womanRatio = table->entries[table->count - 1].ratio;

        bool kliff = ParsePivotFor(element, table, name, "Kliff", CHAR_KLIFF);
        bool oongka = ParsePivotFor(element, table, name, "Oongka", CHAR_OONGKA);
        strcpy_s(name, sizeof(PIVOT_DAMIANE), PIVOT_DAMIANE);

        if (kliff && oongka)
        {
            g_pivotCount = table->count;
            g_pivotEntries = table->entries;
            Log("camera height: table ready (keys %u %u %u, a woman's value %.3f)",
                g_pivotKey[CHAR_KLIFF], g_pivotKey[CHAR_DAMIANE], g_pivotKey[CHAR_OONGKA], g_womanRatio);
        }
        else
            Log("camera height: the game did not take the characters' entries - left as it is");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("camera height: could not read the camera presets - left as it is");
    }
}

static bool __fastcall HookedPivotParse(void** element, PivotTable* table)
{
    bool parsed = g_originalPivotParse(element, table);

    if (parsed)
        AddPivotEntries(element, table);

    return parsed;
}

void CameraHeightInit()
{
    BYTE* target = (BYTE*)AddressOf(ADDR_CAMERAPIVOTPARSER);

    if (!FunctionHookable(target, PIVOT_PARSE_PROLOGUE, sizeof(PIVOT_PARSE_PROLOGUE), "camera height"))
    {
        Log("camera height: not found on this game version - the camera stays the game's");
        return;
    }

    MH_STATUS init = MH_Initialize();

    if ((init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) ||
        MH_CreateHook(target, (void*)&HookedPivotParse, (void**)&g_originalPivotParse) != MH_OK ||
        MH_EnableHook(target) != MH_OK)
    {
        Log("camera height: could not hook the camera presets");
        return;
    }

    Log("camera height: hooked");
}

// What a body takes before its scale, measured in game to frame the face as
// default Kliff's. A man: what the game does for a character with no entry
// (it behaves as about 0.9, not 1). A woman: what the game gives Damiane, a
// dwarf woman a little less.
static const float PIVOT_MAN = 0.90f, PIVOT_DWARF_WOMAN = 0.94f;

static float PivotBodyFactor(int gender, int race)
{
    if (gender != GENDER_FEMALE)
        return PIVOT_MAN;

    return race == RACE_DWARF ? g_womanRatio * PIVOT_DWARF_WOMAN : g_womanRatio;
}

void CameraHeightPoll()
{
    PivotEntry* entries = g_pivotEntries;

    if (!entries)
        return;

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
    {
        int gender = 0, race = 0;
        float body = IdentityBaseScale(ch), own = IdentityOwnScale(ch);

        if (!IdentityLoaded(ch, &gender, &race) || body <= 0 || own <= 0)
            continue;

        float ratio = PivotBodyFactor(gender, race) * body * (100 + IdentityHeight(ch)) / 100.0f / own;

        if (ratio == g_pivotWritten[ch])
            continue;

        __try
        {
            for (uint32_t i = 0; i < g_pivotCount; ++i)
                if (entries[i].character == g_pivotKey[ch])
                    entries[i].ratio = ratio;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            return;
        }

        g_pivotWritten[ch] = ratio;
        Log("camera height: %S %.3f (gender %d race %d, scale %.3f height %+d%%)", CHARACTER_NAMES[ch], ratio, gender, race, body, IdentityHeight(ch));
    }
}
