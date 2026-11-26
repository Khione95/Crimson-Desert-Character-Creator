#include "pch.h"
#include "underwear.h"
#include "addresses.h"
#include "game.h"
#include "identity.h"
#include "log.h"

#include "MinHook.h"

// The game asks one function how visible each part of a character is (rva B63920:
// visibility controller, the part's name key, the part's entry, the pass) when it
// builds or moves a part, then shows the part by the alpha it returns (rva 2FD38C0:
// the visual object's +0x130, the key, the alpha), or leaves it below 0. Underwear
// is a part of every body, with a row of its own in the players' descriptions so
// that it is asked about (tools/build_data.py). From the controller: +0x88 the
// character's visual object, +0xB8, +0x20 its customization controller, as the
// barber goes (rva 11344C0); the object's +0x220, +0x28 is the parts' rows (rva 519CD0
// finds one). How this works was learned from Gear Hider (see THIRD_PARTY.txt).

static const DWORD KNOWN_TIMESTAMP = 0x6B07E5E9, KNOWN_IMAGE_SIZE = 0x13D05000;
static const uintptr_t PART_ALPHA = 0xBE6470, INTERN = 0x1568E50, SHOW_PART = 0x31950F0, FIND_ROW = 0x576F30;
static const unsigned char PART_ALPHA_START[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x45, 0x0F, 0xB6, 0x58, 0x20, 0x48, 0x8B, 0xD9, 0x41, 0x80, 0xFB, 0x03 };
static const unsigned char SHOW_PART_START[] = { 0x48, 0x83, 0xEC, 0x68, 0x8B, 0x02, 0x4C, 0x8D, 0x44, 0x24, 0x40, 0x45, 0x33, 0xD2 };
static const unsigned char FIND_ROW_START[] = { 0x48, 0x83, 0xEC, 0x08, 0x83, 0x79, 0x04, 0x00, 0x4C, 0x8B, 0xC1 };

typedef float(__fastcall* PartAlphaFn)(uintptr_t, const uint32_t*, uintptr_t, uint8_t);
typedef void*(__fastcall* InternFn)(uint32_t*, const char*, int, int);
typedef void(__fastcall* ShowPartFn)(uintptr_t, const uint32_t*, float, uint64_t, uint8_t);
typedef uintptr_t(__fastcall* FindRowFn)(uintptr_t, const uint32_t*);

static PartAlphaFn g_original = NULL;
static InternFn g_intern = NULL;
static ShowPartFn g_showPart = NULL;
static FindRowFn g_findRow = NULL;
static uint32_t g_key = 0;
static bool g_logged[CHARACTER_COUNT];

// The heroes' visibility controllers, seen in the hook: no way back from a
// customization controller is known. A preview copy has its own.
struct Known
{
    uintptr_t controller;
    uintptr_t visibility;
    bool hidden;
};

static const int KNOWN_MAX = 32;
static Known g_known[KNOWN_MAX];
static int g_knownNext = 0;
static SRWLOCK g_knownLock = SRWLOCK_INIT;
static uintptr_t volatile g_lastSeen = 0;

static uintptr_t CustomizationOf(uintptr_t visibility)
{
    return *(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(visibility + 0x88) + 0xB8) + 0x20);
}

static void Remember(uintptr_t visibility)
{
    __try
    {
        uintptr_t controller = CustomizationOf(visibility);

        if (GameCharacterOfController(controller) < 0)
            return;

        AcquireSRWLockExclusive(&g_knownLock);
        int at = -1;

        for (int i = 0; i < KNOWN_MAX && at < 0; ++i)
            if (g_known[i].controller == controller)
                at = i;

        if (at < 0)
        {
            at = g_knownNext;
            g_knownNext = (g_knownNext + 1) % KNOWN_MAX;
            g_known[at] = {};
        }

        if (g_known[at].visibility != visibility)
            g_known[at].hidden = false;

        g_known[at].controller = controller;
        g_known[at].visibility = visibility;
        ReleaseSRWLockExclusive(&g_knownLock);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
}

static void NameKey()
{
    // Named once, on the game's thread, as the barber names its settings.
    if (!g_key)
        g_intern(&g_key, "Underwear", 1, 0x2FFFF);
}

static bool IsHiddenUnderwear(uintptr_t visibility, const uint32_t* key)
{
    __try
    {
        NameKey();

        if (!g_key || *key != g_key)
            return false;

        int ch = GameCharacterOfController(CustomizationOf(visibility));

        if (ch < 0 || !IdentityHideUnderwear(ch))
            return false;

        if (!g_logged[ch])
        {
            g_logged[ch] = true;
            Log("underwear: hidden on %S", CHARACTER_NAMES[ch]);
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static float __fastcall HookedPartAlpha(uintptr_t visibility, const uint32_t* key, uintptr_t entry, uint8_t pass)
{
    if (visibility != g_lastSeen)
    {
        g_lastSeen = visibility;
        Remember(visibility);
    }

    if (IsHiddenUnderwear(visibility, key))
        return 0.0f;

    return g_original(visibility, key, entry, pass);
}

// Shows or hides the part now. To show it, the game's answer: an armor may be hiding it.
static void Publish(uintptr_t visibility, uintptr_t controller, bool hide)
{
    __try
    {
        if (CustomizationOf(visibility) != controller)
            return;

        NameKey();

        if (!g_key)
            return;

        uintptr_t visual = *(uintptr_t*)(visibility + 0x88);
        uintptr_t parts = *(uintptr_t*)(visual + 0x130);

        if (hide)
        {
            g_showPart(parts, &g_key, 0.0f, 0, 0);
            return;
        }

        uintptr_t row = g_findRow(*(uintptr_t*)(visual + 0x220) + 0x28, &g_key);

        if (!row)
            return;

        float alpha = g_original(visibility, &g_key, row, 0);

        if (alpha >= 0.0f)
            g_showPart(parts, &g_key, alpha, 0, 0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("underwear: could not change the part");
    }
}

// As the barber hides and shows parts on its copy (rva 1133A60), under its reason 3.
static const uintptr_t HIDE_PARTS = 0x30DAFD0, SHOW_PARTS = 0x30DB360;
static const unsigned char HIDE_PARTS_START[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x44, 0x88, 0x4C, 0x24, 0x20, 0x44, 0x88, 0x44, 0x24, 0x18 };

struct KeyList
{
    const uint32_t* keys;
    uint32_t count;
};

typedef void(__fastcall* HidePartsFn)(uintptr_t, const KeyList*, uint8_t, uint8_t, uint64_t, uint64_t, uint8_t);
typedef void(__fastcall* ShowPartsFn)(uintptr_t, const KeyList*, uint8_t, uint8_t, uint8_t);

static HidePartsFn g_hideParts = NULL;
static ShowPartsFn g_showParts = NULL;

// The armor G hides (the barber's own key, the editor's): the headgear first.
static const char* const ARMOR_PARTS[] = { "Helm", "Mask", "Shoulder", "Upperbody", "Hand", "Lowerbody", "Foot", "Cloak", "Cvoak", "Belt" };
static const int ARMOR_COUNT = sizeof(ARMOR_PARTS) / sizeof(ARMOR_PARTS[0]);
static uint32_t g_armorKeys[ARMOR_COUNT];
static bool g_armorNamed = false;

// The parts of a visual object (as the barber's own part lists).
static uintptr_t PartsOfVisual(uintptr_t visual)
{
    return *(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(visual + 0x130)) + 8) + 0xB0);
}

bool ArmorPublish(uintptr_t visual, bool hide, int which)
{
    if (!g_hideParts || !g_intern || !visual)
        return false;

    __try
    {
        // Named on the game's thread, as the barber names its settings.
        if (!g_armorNamed)
        {
            for (int i = 0; i < ARMOR_COUNT; ++i)
                g_intern(&g_armorKeys[i], ARMOR_PARTS[i], 1, 0x2FFFF);

            g_armorNamed = true;
        }

        uint32_t keys[ARMOR_COUNT];
        uint32_t count = 0;

        for (int i = 0; i < ARMOR_COUNT; ++i)
            if (which == ARMOR_ALL || (which == ARMOR_HEADGEAR) == (i == 0))
                keys[count++] = g_armorKeys[i];

        uintptr_t parts = PartsOfVisual(visual);
        KeyList list = { keys, count };

        if (hide)
            g_hideParts(parts, &list, 0, 3, 0, 0, 0);
        else
            g_showParts(parts, &list, 3, 1, 0);

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("armor: could not change the parts");
        return false;
    }
}

// The editor's G (Anywhere): on the character itself while the editor is open.
static volatile LONG g_armorStep[CHARACTER_COUNT];     // 0 shown, 1 the headgear off, 2 all armor off
static int g_armorShown[CHARACTER_COUNT];               // the step put on
static uintptr_t g_armorVisibility[CHARACTER_COUNT];    // of the parts it was put on (they are built again)

void ArmorSetStep(int ch, int step)
{
    if (ch >= 0 && ch < CHARACTER_COUNT)
        InterlockedExchange(&g_armorStep[ch], step);
}

void ArmorUpdate(uintptr_t controller, int ch, bool preview)
{
    if (preview || ch < 0 || ch >= CHARACTER_COUNT || !g_hideParts)
        return;

    int step = (int)g_armorStep[ch];
    uintptr_t visibility = UnderwearVisibilityOf(controller);

    // Parts built again (a change in the editor) show their armor: put on again.
    if (visibility != g_armorVisibility[ch])
    {
        g_armorVisibility[ch] = visibility;
        g_armorShown[ch] = 0;
    }

    if (!visibility || step == g_armorShown[ch])
        return;

    uintptr_t visual = 0;

    __try
    {
        visual = *(uintptr_t*)(visibility + 0x88);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return;
    }

    // Back to all shown first, then what this step hides.
    if (g_armorShown[ch])
        ArmorPublish(visual, false, ARMOR_ALL);

    if (step)
        ArmorPublish(visual, true, step == 1 ? ARMOR_HEADGEAR : ARMOR_ALL);

    g_armorShown[ch] = step;
    Log("armor: %S %s", CHARACTER_NAMES[ch], step == 2 ? "all armor hidden" : step == 1 ? "headgear hidden" : "armor shown");
}

#if CC_BARBER
static void BarberPublish(uintptr_t visual, bool hide)
{
    __try
    {
        NameKey();

        if (!g_key)
            return;

        uintptr_t parts = *(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(visual + 0x130)) + 8) + 0xB0);
        KeyList list = { &g_key, 1 };

        if (hide)
            g_hideParts(parts, &list, 0, 3, 0, 0, 0);
        else
            g_showParts(parts, &list, 3, 1, 0);

        Log("underwear: barber's copy %s", hide ? "hidden" : "shown");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("underwear: could not change the barber's copy");
    }
}
#endif

uintptr_t UnderwearVisibilityOf(uintptr_t controller)
{
    uintptr_t visibility = 0;
    AcquireSRWLockShared(&g_knownLock);

    for (int i = 0; i < KNOWN_MAX && !visibility; ++i)
        if (g_known[i].controller == controller)
            visibility = g_known[i].visibility;

    ReleaseSRWLockShared(&g_knownLock);
    return visibility;
}

void UnderwearUpdate(uintptr_t controller, int ch, bool preview)
{
    if (!g_showPart)
        return;

    bool hide = IdentityHideUnderwear(ch);
    uintptr_t visibility = 0;
    bool changed = false;

    AcquireSRWLockExclusive(&g_knownLock);

    int at = -1;

    for (int i = 0; i < KNOWN_MAX && at < 0; ++i)
        if (g_known[i].controller == controller)
            at = i;

    // A copy the hook has not seen starts as the game built it, with underwear.
    if (at < 0 && preview && hide)
    {
        at = g_knownNext;
        g_knownNext = (g_knownNext + 1) % KNOWN_MAX;
        g_known[at] = {};
        g_known[at].controller = controller;
    }

    if (at >= 0 && g_known[at].hidden != hide)
    {
        g_known[at].hidden = hide;
        visibility = g_known[at].visibility;
        changed = true;
    }

    ReleaseSRWLockExclusive(&g_knownLock);

    if (!changed)
        return;

#if CC_BARBER
    if (preview && g_hideParts)
    {
        uintptr_t visual = BarberVisualFor(controller);

        if (visual)
        {
            BarberPublish(visual, hide);
            return;
        }
    }
#endif

    if (visibility)
        Publish(visibility, controller, hide);
}

void UnderwearInit()
{
    uint8_t* base = (uint8_t*)GetModuleHandleW(NULL);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);

    if (nt->FileHeader.TimeDateStamp != KNOWN_TIMESTAMP || nt->OptionalHeader.SizeOfImage != KNOWN_IMAGE_SIZE)
    {
        Log("underwear: another game build - Hide underwear stays off");
        return;
    }

    // The game's functions, as they are or with another plugin's hook on them (a gear
    // hider hooks the part check too: a player's Hide underwear was off for it, with
    // "another game build" in the log, 2026-11-13): hooked on top, called as they are.
    bool partCheck = CodeUsable(base + PART_ALPHA, PART_ALPHA_START, sizeof(PART_ALPHA_START), "underwear (the part check)");
    bool showPart = CodeUsable(base + SHOW_PART, SHOW_PART_START, sizeof(SHOW_PART_START), "underwear (showing a part)");
    bool findRow = CodeUsable(base + FIND_ROW, FIND_ROW_START, sizeof(FIND_ROW_START), "underwear (the part's row)");

    if (!partCheck || !showPart || !findRow)
    {
        Log("underwear: the game's code is not as expected - Hide underwear, the heel fix and G's armor hiding stay off");
        return;
    }

    if (CodeUsable(base + HIDE_PARTS, HIDE_PARTS_START, sizeof(HIDE_PARTS_START), "underwear (hiding parts)"))
    {
        g_hideParts = (HidePartsFn)(base + HIDE_PARTS);
        g_showParts = (ShowPartsFn)(base + SHOW_PARTS);
    }

    g_intern = (InternFn)(base + INTERN);
    g_findRow = (FindRowFn)(base + FIND_ROW);
    MH_STATUS init = MH_Initialize();

    if ((init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) ||
        MH_CreateHook(base + PART_ALPHA, (void*)&HookedPartAlpha, (void**)&g_original) != MH_OK ||
        MH_EnableHook(base + PART_ALPHA) != MH_OK)
    {
        Log("underwear: could not hook the part check");
        return;
    }

    g_showPart = (ShowPartFn)(base + SHOW_PART);
    Log("underwear: on");
}
