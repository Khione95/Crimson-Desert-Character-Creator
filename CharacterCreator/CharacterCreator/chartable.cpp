#include "pch.h"
#include "chartable.h"
#include "addresses.h"
#include "log.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "MinHook.h"

// The CharacterInfoManager (its vtable and the game's pointer to it come from
// addresses.h) and its layout since the game update of 2026-11-26 (the game's own
// lookup is rva 3EA690 on build 6B07E5E9):
//   +0x18      pointer to the characters' slots, 0x30 bytes each: +0x00 u32 key,
//              +0x08 the name (string object -> text), +0x10 / +0x14 where the
//              entry is in the game's files, +0x20 pointer to the entry, +0x28 the
//              time the game may let it go
//   +0x20 u32  number of characters
// The entries are made only when the game asks for one (the lookup below, which
// keeps it 30 s after each time it is asked for), and let go again by the manager's
// update once that time is past: a value written into an entry lasts only until
// the game makes it again. So entries are asked for through the game's own lookup
// (an entry it gives stays for 30 s), and the loader is hooked to set the values
// again in every entry the game makes (CharTableHookLoader). The entry starts with
// u32 key, u32 index; its name is no longer in it.
// (2026-11-13 to 2026-11-19: +0x20 the slots of 0x18 bytes, the entry at +0x08,
// +0x28 the number; the name at entry+0. Before: +0x08 the number, +0x58 an array
// of entry pointers.)
static const size_t MANAGER_SLOTS = 0x18, MANAGER_COUNT = 0x20, SLOT_SIZE = 0x30, SLOT_NAME = 0x08, SLOT_ENTRY = 0x20;

// The game's lookup (manager, index) -> the entry, made if it is not there (NULL if
// the game cannot yet), and the loader it calls: the only code that makes an entry,
// (manager, status, index) -> status, 0 = made. Build 6B07E5E9.
static const uintptr_t LOOKUP = 0x3EA690, LOADER = 0x3EC780;
static const unsigned char LOOKUP_START[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57 };
static const unsigned char LOADER_START[] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57 };
typedef void*(__fastcall* LookupFn)(uintptr_t manager, uint32_t index);
typedef int*(__fastcall* LoaderFn)(uintptr_t manager, int* status, uint16_t index);
static LookupFn g_lookup = NULL;
static LoaderFn g_loader = NULL;
static CharTableLoadedFn g_onLoaded = NULL;

static uintptr_t g_manager = 0;
static uintptr_t g_entries = 0;
static int g_count = 0;

static bool SafeRead(uintptr_t address, void* out, size_t size)
{
    __try
    {
        memcpy(out, (const void*)address, size);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static bool SafeWrite(uintptr_t address, const void* data, size_t size)
{
    __try
    {
        memcpy((void*)address, data, size);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static uintptr_t Lookup(uintptr_t manager, int index)
{
    __try
    {
        return (uintptr_t)g_lookup(manager, (uint32_t)index);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

// The entry, through the game's lookup: made if the game has let it go, and kept
// for 30 s from now. (Without the lookup: as it is now, if there.)
static uintptr_t Entry(int index)
{
    uint64_t p = 0;

    if (index < 0 || index >= g_count || !g_manager)
        return 0;

    if (g_lookup)
        return Lookup(g_manager, index);

    if (!SafeRead(g_entries + (size_t)index * SLOT_SIZE + SLOT_ENTRY, &p, 8))
        return 0;

    return (uintptr_t)p;
}

static int* __fastcall HookedLoader(uintptr_t manager, int* status, uint16_t index)
{
    int* result = g_loader(manager, status, index);
    uint64_t slots = 0, entry = 0;

    if (result && *result == 0 && manager && manager == g_manager && g_onLoaded &&
        SafeRead(manager + MANAGER_SLOTS, &slots, 8) && slots &&
        SafeRead((uintptr_t)slots + (size_t)index * SLOT_SIZE + SLOT_ENTRY, &entry, 8) && entry)
        g_onLoaded(index, (uintptr_t)entry);

    return result;
}

void CharTableHookLoader(CharTableLoadedFn onLoaded)
{
    uint8_t* base = (uint8_t*)GetModuleHandleA(NULL);

    if (!AddressesKnownBuild())
    {
        Log("character table: another game build - entries are read as the game has them");
        return;
    }

    if (CodeUsable(base + LOOKUP, LOOKUP_START, sizeof(LOOKUP_START), "character table (the lookup)"))
        g_lookup = (LookupFn)(base + LOOKUP);

    if (!CodeUsable(base + LOADER, LOADER_START, sizeof(LOADER_START), "character table (the loader)"))
    {
        Log("character table: the loader is not as expected - values last until the game makes an entry again");
        return;
    }

    MH_STATUS init = MH_Initialize();
    g_onLoaded = onLoaded;

    if ((init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) ||
        MH_CreateHook(base + LOADER, (void*)&HookedLoader, (void**)&g_loader) != MH_OK ||
        MH_EnableHook(base + LOADER) != MH_OK)
    {
        Log("character table: could not hook the loader");
        return;
    }

    Log("character table: entries asked for through the game's lookup%s; the values set again in each entry the game makes",
        g_lookup ? "" : " (not usable: read as they are)");
}

bool CharTableWriteEntry(uintptr_t entry, size_t offset, const void* data, size_t size)
{
    return entry && SafeWrite(entry + offset, data, size);
}

// ---------------------------------------------------------------------------
// The entry's fields, found by their names. The game's entry reader (rva 17DB0F0
// on build 6B07E5E9) reads one field after another into the entry, and after each
// read that fails it logs "CharacterInfo의 <field>를 읽어들이는데 실패했다": the
// read's destination (lea rdx,[entry+X]) comes just before that message's lea.
// The game update of 2026-11-26 moved most fields by 2 or 4 bytes (a header field
// went, _interactionCategoryGroupInfoForPlayer came): with the old places the
// women's values went into Kliff's appearance name and faction, and the game
// took him for Damiane. The places of the known build are the fallback.
// ---------------------------------------------------------------------------

static const char* const GAME_FIELD_NAMES[CF_COUNT] = {
    "_upperActionChartPackageGroupName", "_lowerActionChartPackageGroupName", "_characterGamePlayDataName",
    "_skeletonName", "_skeletonVariationName", "_playerIndex", "_defaultActionActionIndex",
    "_tribeInfoWrapper", "_characterTribeAndGenderString" };
static const size_t KNOWN_FIELD_OFFSETS[CF_COUNT] = { 0x7A, 0x78, 0x8C, 0x86, 0x7E, 0x92, 0xE0, 0x74, 0x7C };
static size_t g_fieldOffsets[CF_COUNT];
static INIT_ONCE g_fieldsOnce = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK FindFields(PINIT_ONCE, PVOID, PVOID*)
{
    const unsigned char PREFIX[] = "CharacterInfo\xEC\x9D\x98 _";
    const size_t PREFIX_LEN = sizeof(PREFIX) - 1;
    uintptr_t module = (uintptr_t)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(module + ((IMAGE_DOS_HEADER*)module)->e_lfanew);
    uintptr_t message[CF_COUNT] = {};
    int messages[CF_COUNT] = {};
    uintptr_t ref[CF_COUNT] = {};
    int refs[CF_COUNT] = {};
    size_t found[CF_COUNT] = {};

    // The messages, in the game's data.
    IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);

    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
    {
        if ((sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) || !(sec->Characteristics & IMAGE_SCN_CNT_INITIALIZED_DATA))
            continue;

        const unsigned char* p = (const unsigned char*)(module + sec->VirtualAddress);
        size_t n = sec->Misc.VirtualSize;

        __try
        {
            for (size_t o = 0; o + PREFIX_LEN + 64 <= n; ++o)
            {
                if (p[o] != 'C' || memcmp(p + o, PREFIX, PREFIX_LEN) != 0)
                    continue;

                const char* name = (const char*)p + o + PREFIX_LEN - 1;

                for (int f = 0; f < CF_COUNT; ++f)
                {
                    size_t len = strlen(GAME_FIELD_NAMES[f]);
                    char after = name[len];

                    if (memcmp(name, GAME_FIELD_NAMES[f], len) == 0 && !isalnum((unsigned char)after) && after != '_')
                    {
                        message[f] = (uintptr_t)(p + o);
                        ++messages[f];
                    }
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    // Where the code takes each message's address (lea reg,[rip+x]), and the read
    // before it.
    sec = IMAGE_FIRST_SECTION(nt);

    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
    {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) || (sec->Characteristics & IMAGE_SCN_MEM_WRITE))
            continue;

        const unsigned char* p = (const unsigned char*)(module + sec->VirtualAddress);
        size_t n = sec->Misc.VirtualSize;

        __try
        {
            for (size_t o = 0x40; o + 7 <= n; ++o)
            {
                if (p[o + 1] != 0x8D || (p[o] != 0x48 && p[o] != 0x4C) || (p[o + 2] & 0xC7) != 0x05)
                    continue;

                uintptr_t target = (uintptr_t)(p + o + 7) + *(const int32_t*)(p + o + 3);

                for (int f = 0; f < CF_COUNT; ++f)
                {
                    if (!message[f] || target != message[f])
                        continue;

                    ref[f] = (uintptr_t)(p + o);
                    ++refs[f];

                    // The nearest lea rdx,[reg+disp] before it (disp8 or disp32).
                    found[f] = 0;

                    for (size_t q = o - 1; q > o - 0x40; --q)
                    {
                        unsigned char m = p[q + 2], mod = m >> 6, reg = (m >> 3) & 7, rm = m & 7;

                        if (p[q] != 0x48 || p[q + 1] != 0x8D || reg != 2 || (mod != 1 && mod != 2) || rm == 4 || rm == 5)
                            continue;

                        intptr_t d = mod == 1 ? (intptr_t)(int8_t)p[q + 3] : (intptr_t)*(const int32_t*)(p + q + 3);

                        if (d > 0 && d < 0x400)
                            found[f] = (size_t)d;

                        break;
                    }
                }
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    bool known = AddressesKnownBuild();
    int same = 0, moved = 0, missing = 0;
    char text[512] = "";

    for (int f = 0; f < CF_COUNT; ++f)
    {
        size_t got = messages[f] == 1 && refs[f] == 1 ? found[f] : 0;
        g_fieldOffsets[f] = got ? got : (known ? KNOWN_FIELD_OFFSETS[f] : 0);

        char one[96];
        sprintf_s(one, " %s +0x%zX%s", GAME_FIELD_NAMES[f], g_fieldOffsets[f],
                  !got ? " (not found)" : got != KNOWN_FIELD_OFFSETS[f] ? " (moved)" : "");
        strcat_s(text, one);

        if (!got)
            ++missing;
        else if (got != KNOWN_FIELD_OFFSETS[f])
            ++moved;
        else
            ++same;
    }

    if (missing || moved)
        Log("character table fields: %d as known, %d moved, %d not found%s:%s", same, moved, missing,
            missing && !known ? " (left alone)" : "", text);
    else
        Log("character table fields: found where expected (player index +0x%zX, skeleton +0x%zX, action +0x%zX)",
            g_fieldOffsets[CF_PLAYER_INDEX], g_fieldOffsets[CF_SKELETON], g_fieldOffsets[CF_DEFAULT_ACTION]);

    return TRUE;
}

size_t CharTableFieldOffset(int field)
{
    InitOnceExecuteOnce(&g_fieldsOnce, FindFields, NULL, NULL);
    return field >= 0 && field < CF_COUNT ? g_fieldOffsets[field] : 0;
}

uintptr_t CharTableEntry(int index)
{
    return Entry(index);
}

// The name is reached through two pointers: slot+8 -> string object -> text, so
// it is known without the entry (entry+0 from the 2026-10-30 update to 2026-11-19,
// entry+8 before).
bool CharTableName(int index, char* out, size_t size)
{
    uint64_t object = 0, text = 0;

    if (index < 0 || index >= g_count || !SafeRead(g_entries + (size_t)index * SLOT_SIZE + SLOT_NAME, &object, 8) ||
        !object || !SafeRead((uintptr_t)object, &text, 8) || !text || !SafeRead((uintptr_t)text, out, size - 1))
        return false;

    out[size - 1] = 0;

    for (size_t i = 0; i < size - 1; ++i)
    {
        if (out[i] == 0)
            break;

        if (out[i] < 0x20 || out[i] >= 0x7F)
        {
            out[i] = 0;
            break;
        }
    }

    return true;
}

// A manager candidate is accepted when its first entry is named "Kliff".
static bool Accept(uintptr_t manager)
{
    uint32_t count = 0;
    uint64_t entries = 0;

    if (!SafeRead(manager + MANAGER_COUNT, &count, 4) || count < 100 || count > 100000 ||
        !SafeRead(manager + MANAGER_SLOTS, &entries, 8) || !entries)
        return false;

    g_manager = manager;
    g_entries = (uintptr_t)entries;
    g_count = (int)count;

    char name[16];

    if (CharTableName(0, name, sizeof(name)) && strcmp(name, "Kliff") == 0)
        return true;

    g_manager = g_entries = 0;
    g_count = 0;
    return false;
}

// Logs where the game keeps a pointer to the manager inside its own module,
// so a later version can read it directly instead of searching.
static void LogGlobalReferences()
{
    uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
    IMAGE_NT_HEADERS64* nt = (IMAGE_NT_HEADERS64*)(base + dos->e_lfanew);
    uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
    int found = 0;

    for (uintptr_t a = base; a < end && found < 8; )
    {
        MEMORY_BASIC_INFORMATION mbi;

        if (VirtualQuery((LPCVOID)a, &mbi, sizeof(mbi)) != sizeof(mbi))
            break;

        uintptr_t re = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        DWORD p = mbi.Protect & 0xFF;

        if (mbi.State == MEM_COMMIT && (p == PAGE_READWRITE || p == PAGE_WRITECOPY) && !(mbi.Protect & PAGE_GUARD))
        {
            __try
            {
                for (const uint64_t* q = (const uint64_t*)a; (uintptr_t)(q + 1) <= re && found < 8; ++q)
                {
                    if (*q == g_manager)
                    {
                        Log("  manager pointer stored at module+%llX", (unsigned long long)((uintptr_t)q - base));
                        ++found;
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }

        a = re;
    }

    if (!found)
        Log("  no manager pointer in the module's data");
}

// The game's own pointer to the manager: instant, but only set once the
// world has been loaded.
static bool FindFast()
{
    uint64_t manager = 0, vtable = 0;

    if (!AddressOf(ADDR_MANAGERPOINTER) || !AddressOf(ADDR_MANAGERVTABLE) ||
        !SafeRead(AddressOf(ADDR_MANAGERPOINTER), &manager, 8) || !manager ||
        !SafeRead((uintptr_t)manager, &vtable, 8) || vtable != AddressOf(ADDR_MANAGERVTABLE))
        return false;

    return Accept((uintptr_t)manager);
}

// Follows the game's pointer, so a table rebuilt by the game is picked up.
bool CharTableAvailable()
{
    uint64_t current = 0;

    if (AddressOf(ADDR_MANAGERPOINTER) && SafeRead(AddressOf(ADDR_MANAGERPOINTER), &current, 8) && current &&
        current == g_manager)
    {
        // The same manager gets a new list of entries while the game starts
        // (since the 2026-10-30 update): the old one is freed.
        uint32_t count = 0;
        uint64_t entries = 0;

        if (SafeRead(g_manager + MANAGER_COUNT, &count, 4) && SafeRead(g_manager + MANAGER_SLOTS, &entries, 8) && entries && count &&
            count <= 100000)
        {
            g_entries = (uintptr_t)entries;
            g_count = (int)count;
        }

        return true;
    }

    g_manager = g_entries = 0;
    g_count = 0;
    return FindFast();
}

uintptr_t CharTableInstance()
{
    return g_manager;
}

uintptr_t CharTableList()
{
    return g_entries;
}

bool CharTableFind()
{
    if (g_manager || FindFast())
        return true;

    uint64_t vtable = AddressOf(ADDR_MANAGERVTABLE);

    if (!vtable)
        return false;

    DWORD t0 = GetTickCount();

    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uintptr_t address = (uintptr_t)si.lpMinimumApplicationAddress;

    while (address < (uintptr_t)si.lpMaximumApplicationAddress)
    {
        MEMORY_BASIC_INFORMATION mbi;

        if (VirtualQuery((LPCVOID)address, &mbi, sizeof(mbi)) != sizeof(mbi))
            break;

        uintptr_t rs = (uintptr_t)mbi.BaseAddress, re = rs + mbi.RegionSize;

        if (re <= rs)
            break;

        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && (mbi.Protect & 0xFF) == PAGE_READWRITE &&
            !(mbi.Protect & PAGE_GUARD))
        {
            // Read the region directly; memory freed meanwhile only ends
            // this region's search.
            __try
            {
                for (const uint64_t* q = (const uint64_t*)rs; (uintptr_t)(q + 1) <= re; ++q)
                {
                    if (*q == vtable && Accept((uintptr_t)q))
                    {
                        Log("character table found: manager %016llX, %d characters (%lu ms)",
                            (unsigned long long)g_manager, g_count, GetTickCount() - t0);
                        LogGlobalReferences();
                        return true;
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
            }
        }

        address = re;
    }

    Log("character table not found (%lu ms)", GetTickCount() - t0);
    return false;
}

int CharTableCount()
{
    return g_count;
}

static bool FieldsKnown()
{
    for (int f = 0; f <= CF_DEFAULT_ACTION; ++f)
        if (!CharTableFieldOffset(f))
            return false;

    return true;
}

bool CharTableRead(int index, CharacterFields* out)
{
    uintptr_t e = FieldsKnown() ? Entry(index) : 0;

    return e &&
        SafeRead(e + CharTableFieldOffset(CF_UPPER_CHART), &out->appearance, 2) &&
        SafeRead(e + CharTableFieldOffset(CF_LOWER_CHART), &out->prefab, 2) &&
        SafeRead(e + CharTableFieldOffset(CF_GAMEPLAY_DATA), &out->skeleton, 2) &&
        SafeRead(e + CharTableFieldOffset(CF_SKELETON), &out->lookup24, 2) &&
        SafeRead(e + CharTableFieldOffset(CF_SKELETON_VARIATION), &out->lookup25, 2) &&
        SafeRead(e + CharTableFieldOffset(CF_PLAYER_INDEX), &out->f36, 2) &&
        SafeRead(e + CharTableFieldOffset(CF_DEFAULT_ACTION), &out->action, 4);
}

bool CharTableWrite(int index, const CharacterFields& f)
{
    uintptr_t e = FieldsKnown() ? Entry(index) : 0;

    return e &&
        SafeWrite(e + CharTableFieldOffset(CF_UPPER_CHART), &f.appearance, 2) &&
        SafeWrite(e + CharTableFieldOffset(CF_LOWER_CHART), &f.prefab, 2) &&
        SafeWrite(e + CharTableFieldOffset(CF_GAMEPLAY_DATA), &f.skeleton, 2) &&
        SafeWrite(e + CharTableFieldOffset(CF_SKELETON), &f.lookup24, 2) &&
        SafeWrite(e + CharTableFieldOffset(CF_SKELETON_VARIATION), &f.lookup25, 2) &&
        SafeWrite(e + CharTableFieldOffset(CF_PLAYER_INDEX), &f.f36, 2) &&
        SafeWrite(e + CharTableFieldOffset(CF_DEFAULT_ACTION), &f.action, 4);
}

int CharTableIndexOf(const char* name)
{
    char buffer[64];

    for (int i = 0; i < g_count; ++i)
    {
        if (CharTableName(i, buffer, sizeof(buffer)) && strcmp(buffer, name) == 0)
            return i;
    }

    return -1;
}

bool CharTableReadRaw(int index, size_t offset, void* out, size_t size)
{
    uintptr_t e = Entry(index);
    return e && SafeRead(e + offset, out, size);
}

bool CharTableWriteRaw(int index, size_t offset, const void* data, size_t size)
{
    uintptr_t e = Entry(index);
    return e && SafeWrite(e + offset, data, size);
}
