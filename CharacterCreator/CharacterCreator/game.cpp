#include "pch.h"
#include "game.h"
#include "heels.h"
#include "identity.h"
#include "menu.h"
#include "eyes.h"
#include "addresses.h"
#include "log.h"
#include "switches.h"
#include "underwear.h"

#include "MinHook.h"

#include <string.h>

// ---------------------------------------------------------------------------
// Game functions (addresses.h finds them on every game build)
// ---------------------------------------------------------------------------

// CharacterCustomizationController vtable and the slot hooked to get onto a
// game thread. Slot 1 is called for every controller many times per second.
static const char* CONTROLLER_RTTI = ".?AVCharacterCustomizationController@pa@@";
static const int HOOK_SLOT = 1;

// SetDecoration(controller, index, value, unused): writes one appearance
// value, marks the controller as changed and refreshes its materials. The
// value is first passed through NormalizeDecoration(controller, index, value),
// as the game's callers do (since the 2026-10-30 update; before, SetDecoration
// did it itself).
// QueueMeshChange(controller + 0xF8, {slot, old, new}): registers a mesh swap;
// the caller then writes the new option into the mesh list, like the barber.
// Rebuild(controller, holder): what the barber calls after copying a look in.
// Since the 2026-10-30 update it takes a second object (from the character's
// scene, its list at +0x38 / +0x40), and does nothing without it: the plugin
// keeps the one the game last passed for each controller (HookedRebuild).

typedef bool(__fastcall* SetDecorationFn)(uintptr_t controller, uint32_t index, uint8_t value, uint8_t unused);
typedef uint8_t(__fastcall* NormalizeDecorationFn)(uintptr_t controller, uint32_t index, uint8_t value);
typedef void(__fastcall* QueueMeshChangeFn)(uintptr_t queue, const uint8_t* change);
typedef void(__fastcall* RebuildFn)(uintptr_t controller, uintptr_t holder);
typedef uint64_t(__fastcall* SlotFn)(uint64_t, uint64_t, uint64_t, uint64_t);

static uintptr_t g_base = 0;
static uintptr_t g_controllerVtable = 0;
static SetDecorationFn g_setDecorationRaw = NULL;
static NormalizeDecorationFn g_normalizeDecoration = NULL;
static QueueMeshChangeFn g_queueMeshChange = NULL;
static RebuildFn g_rebuildRaw = NULL;
static RebuildFn g_originalRebuild = NULL;

// The holder the game last passed to Rebuild, for each controller, and when.
static const int REBUILD_HOLDERS = 64;
static struct { uintptr_t controller, holder; DWORD at; } g_rebuildHolders[REBUILD_HOLDERS];
static SRWLOCK g_rebuildLock = SRWLOCK_INIT;
static int g_rebuildNext = 0;
static volatile LONG g_holderMissingLogged = 0;

static void RememberHolder(uintptr_t controller, uintptr_t holder)
{
    if (!controller || !holder)
        return;

    AcquireSRWLockExclusive(&g_rebuildLock);
    bool known = false;
    DWORD now = GetTickCount();

    for (auto& e : g_rebuildHolders)
        if (e.controller == controller)
        {
            known = e.holder != 0;
            e.holder = holder;
            e.at = now;
            ReleaseSRWLockExclusive(&g_rebuildLock);

            if (!known)
                Log("rebuild: the game's holder for controller %016llX is %016llX", (unsigned long long)controller, (unsigned long long)holder);

            return;
        }

    g_rebuildHolders[g_rebuildNext] = { controller, holder, now };
    g_rebuildNext = (g_rebuildNext + 1) % REBUILD_HOLDERS;
    ReleaseSRWLockExclusive(&g_rebuildLock);
    Log("rebuild: the game's holder for controller %016llX is %016llX", (unsigned long long)controller, (unsigned long long)holder);
}

// A controller gone (or another one at its address): its holder is not used again.
static void ForgetHolder(uintptr_t controller)
{
    AcquireSRWLockExclusive(&g_rebuildLock);

    for (auto& e : g_rebuildHolders)
        if (e.controller == controller)
            e = {};

    ReleaseSRWLockExclusive(&g_rebuildLock);
}

#if CC_BARBER
static void ForgetBarberAsk(uintptr_t controller);
#endif

// When the game last rebuilt this controller itself, 0 if never seen.
static DWORD GameRebuiltAt(uintptr_t controller)
{
    DWORD at = 0;
    AcquireSRWLockShared(&g_rebuildLock);

    for (const auto& e : g_rebuildHolders)
        if (e.controller == controller)
            at = e.at;

    ReleaseSRWLockShared(&g_rebuildLock);
    return at;
}

static bool SafeRead(uintptr_t address, void* out, size_t size);

// The holder is the character's AppearanceTableData, which the controller
// keeps at +0x138 from the start (NPCs that never saw a barber have theirs):
// without a Rebuild seen yet (the game calls it only at the barber), that one.
// A remembered one is used only while it still is such a table.
static const size_t APPEARANCE_TABLE = 0x138;

static uintptr_t HolderOf(uintptr_t controller)
{
    uintptr_t holder = 0;
    AcquireSRWLockShared(&g_rebuildLock);

    for (const auto& e : g_rebuildHolders)
        if (e.controller == controller)
            holder = e.holder;

    ReleaseSRWLockShared(&g_rebuildLock);

    uintptr_t own = 0, vtable = 0;
    uintptr_t tableVtable = AddressOf(ADDR_APPEARANCETABLEVTABLE);

    if (holder && tableVtable && (!SafeRead(holder, &vtable, sizeof(vtable)) || vtable != tableVtable))
        holder = 0;

    if (!holder && tableVtable && SafeRead(controller + APPEARANCE_TABLE, &own, sizeof(own)) && own &&
        SafeRead(own, &vtable, sizeof(vtable)) && vtable == tableVtable)
        holder = own;

    return holder;
}

static volatile LONG g_gameRebuildLogged = 0;

static void __fastcall HookedRebuild(uintptr_t controller, uintptr_t holder)
{
    if (InterlockedExchange(&g_gameRebuildLogged, 1) == 0)
        Log("rebuild: the game rebuilds a controller on thread %lu", GetCurrentThreadId());

    RememberHolder(controller, holder);
    g_originalRebuild(controller, holder);
}

static bool SetDecorationValue(uintptr_t controller, uint32_t index, uint8_t value)
{
    uint8_t v = g_normalizeDecoration ? g_normalizeDecoration(controller, index, value) : value;
    return g_setDecorationRaw(controller, index, v, 0);
}

// ---------------------------------------------------------------------------
// The render context of the thread a rebuild runs on. Since the game update of
// 2026-11-13 a rebuild after appearance values changed updates the materials at
// once, through the calling thread's render context: a byte of the game's own
// thread storage (the exe's TLS block) is the thread's slot among the render
// manager's contexts. While a world loads, the context of the thread CC works on
// is not made yet (its entry is still garbage), and a rebuild then crashed the
// game (rva 40719F0 on build 6AF5D198, 2026-11-13). So CC rebuilds only when that
// context is a real object of the game (or the thread has no slot: the game's own
// other way), and otherwise keeps the rebuild for that character's next update.
// The check is found by the game's own code that makes it, so another build finds
// it again; without it, rebuilds go as before.
// ---------------------------------------------------------------------------

static bool g_contextKnown = false;
static uint32_t g_contextFlag = 0, g_contextSlot = 0, g_contextArray = 0;
static uintptr_t g_contextManager = 0;      // the global that holds the render manager
static uintptr_t g_mainThreadIdAt = 0;      // the global that holds the game's main thread id
static uintptr_t g_imageEnd = 0;
static volatile LONG g_contextWaitLogged = 0, g_contextDoneLogged = 0, g_worldWaitLogged = 0;

static const int KEPT_MAX = 16;
static uintptr_t volatile g_keptRebuild[KEPT_MAX];

static void FindRenderContextCheck()
{
    // mov rax,gs:[58h] / mov rbx,[rax] / mov eax,<flag> / cmp byte [rax+rbx],0 / jne +5 / call <setup> /
    // mov eax,<slot> / movzx eax,byte [rax+rbx] / cmp al,0FFh / je ... / lea rbx,[rax*8] /
    // mov rax,[rbp+<contexts>] / mov rdi,[rbx+rax]   (rbp: the manager, mov rbp,[rip+X] before it)
    static const int16_t PATTERN[] = {
        0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x18, 0xB8, -1, -1, -1, -1, 0x80, 0x3C, 0x18, 0x00,
        0x75, 0x05, 0xE8, -1, -1, -1, -1, 0xB8, -1, -1, -1, -1, 0x0F, 0xB6, 0x04, 0x18, 0x3C, 0xFF, 0x74, -1,
        0x48, 0x8D, 0x1C, 0xC5, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x85, -1, -1, -1, -1, 0x48, 0x8B, 0x3C, 0x03 };
    const size_t n = sizeof(PATTERN) / sizeof(PATTERN[0]);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(g_base + ((const IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    const uint8_t* found = NULL;
    int matches = 0;

    g_imageEnd = g_base + nt->OptionalHeader.SizeOfImage;

    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec)
    {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE) || (sec->Characteristics & IMAGE_SCN_MEM_WRITE))
            continue;

        const uint8_t* p = (const uint8_t*)(g_base + sec->VirtualAddress);
        size_t size = sec->Misc.VirtualSize;

        __try
        {
            for (size_t o = 0; o + n <= size; ++o)
            {
                if (p[o] != 0x65)
                    continue;

                size_t k = 0;

                while (k < n && (PATTERN[k] < 0 || p[o + k] == (uint8_t)PATTERN[k]))
                    ++k;

                if (k == n && ++matches == 1)
                    found = p + o;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
        }
    }

    if (matches != 1)
    {
        Log("rebuild: the game's render context check %s - rebuilds go as before", matches ? "found more than once" : "not found");
        return;
    }

    g_contextFlag = *(const uint32_t*)(found + 13);
    g_contextSlot = *(const uint32_t*)(found + 29);
    g_contextArray = *(const uint32_t*)(found + 52);

    for (const uint8_t* q = found - 7; q > found - 0x200; --q)
        if (q[0] == 0x48 && q[1] == 0x8B && q[2] == 0x2D)
        {
            g_contextManager = (uintptr_t)(q + 7) + *(const int32_t*)(q + 3);
            break;
        }

    if (!g_contextManager || g_contextFlag > 0x1000 || g_contextSlot > 0x1000 || g_contextArray > 0x10000)
    {
        Log("rebuild: the game's render context check is not as expected - rebuilds go as before");
        return;
    }

    g_contextKnown = true;
    Log("rebuild: the game's render context check at +0x%llX (thread storage +0x%X / +0x%X, manager +0x%llX, contexts +0x%X)",
        (unsigned long long)((uintptr_t)found - g_base), g_contextFlag, g_contextSlot, (unsigned long long)(g_contextManager - g_base), g_contextArray);

    // A thread without a slot is checked against the game's main thread a little further on:
    // mov eax,[rdi+rbx] / cmp [rip+X],eax (X: the main thread's id).
    for (const uint8_t* q = found; q < found + 0x200; ++q)
        if (q[0] == 0x8B && q[1] == 0x04 && q[2] == 0x1F && q[3] == 0x39 && q[4] == 0x05)
        {
            g_mainThreadIdAt = (uintptr_t)(q + 9) + *(const int32_t*)(q + 5);
            break;
        }
}

// Whether a rebuild can run on this thread now (see above).
static bool RenderContextReady(int* slotOut)
{
    *slotOut = -1;

    if (!g_contextKnown)
        return true;

    __try
    {
        const uint8_t* storage = *(const uint8_t* const*)__readgsqword(0x58);

        if (!storage || !storage[g_contextFlag])
            return false;       // the game has not set this thread up yet

        uint8_t slot = storage[g_contextSlot];
        *slotOut = slot;

        if (slot == 0xFF)
            return true;        // no context: the game goes its own other way

        uintptr_t manager = *(const uintptr_t*)g_contextManager;
        uintptr_t contexts = manager ? *(const uintptr_t*)(manager + g_contextArray) : 0;
        uintptr_t context = contexts ? *(const uintptr_t*)(contexts + (size_t)slot * 8) : 0;
        uintptr_t vtable = context ? *(const uintptr_t*)context : 0;
        return vtable >= g_base && vtable < g_imageEnd;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// ---------------------------------------------------------------------------
// Whether the world is running (not a loading screen). Since the game update of
// 2026-11-13 a rebuild while a world loads can stop the game for good: it waits
// for a job of its own while the game's main thread waits for the update it runs
// in (a player's loading screen never ended, 2026-11-13; before, it was a crash on
// another thread, see above). Timers after a character appears can't tell: a load
// takes 5 s on one PC and a minute on another. The game's clock can: in a loading
// screen it stands at 0.00, then jumps to the world's hour and runs. The look is
// applied, and rebuilds are done, only once the clock has been seen running since
// the last time it stood at 0.00 or was not there.
//
// The clock: the climate manager's ([world pointer + 8] -> +0x50 -> +0xF48; +0xF70
// before the game update of 2026-11-26, rva 8807DA reads it), its +0x100 an object
// whose virtual +0x100 gives the hour (as Seasons of Pywel reads it). Without a clock on this game build (never a valid hour in the first 90 s),
// the look is applied as before, by the timers alone.
//
// The game stops its clock in places (story scenes with a fixed time of day, a
// paused world): there the clock never "runs", and nothing of the look came - a
// woman's beard stayed, Face Shapes did not show. So a clock that stands at a time
// of day (not the loading screen's 0.00) for 60 s, with no new character since,
// counts as a running world too; at 0.00, after 4 minutes. A loading screen holds
// the world's hour for some seconds before the clock runs (12 s measured).
// ---------------------------------------------------------------------------

static const size_t WORLD_TO_ROOT = 0x08, ROOT_TO_HOLDER = 0x50, HOLDER_TO_CLIMATE = 0xF48, CLIMATE_CLOCK = 0x100, CLOCK_HOUR = 0x100;
static const DWORD CLOCK_EVERY_MS = 250, CLOCK_RUNS_MS = 2000, CLOCK_NONE_MS = 90000;
static const DWORD CLOCK_STANDS_MS = 60000, CLOCK_STANDS_AT_ZERO_MS = 240000;
typedef float(__fastcall* HourFn)(uintptr_t);

static volatile LONG g_worldRunning = 0, g_clockSampledAt = 0, g_clockEverValid = 0, g_clockNoneLogged = 0;
static DWORD g_clockFirstTry = 0, g_clockMovedSince = 0;
static volatile LONG g_clockStandsSince = 0;    // when the clock last changed, or the world last began anew
static int g_clockMoves = 0;
static float g_clockLast = -1.0f;

static bool ReadGameHour(float* out)
{
    uintptr_t world = AddressOf(ADDR_WORLDPOINTER);

    // The way to the clock is this game build's: on another one it may lead to something
    // else (a function of another object called four times a second), so there is no
    // clock then and the look goes by the timers alone.
    if (!world || !g_imageEnd || !AddressesKnownBuild())
        return false;

    __try
    {
        uintptr_t root = *(const uintptr_t*)(world + WORLD_TO_ROOT);
        uintptr_t holder = root ? *(const uintptr_t*)(root + ROOT_TO_HOLDER) : 0;
        uintptr_t climate = holder ? *(const uintptr_t*)(holder + HOLDER_TO_CLIMATE) : 0;
        uintptr_t clock = climate ? *(const uintptr_t*)(climate + CLIMATE_CLOCK) : 0;
        uintptr_t vtable = clock ? *(const uintptr_t*)clock : 0;

        if (vtable < g_base || vtable >= g_imageEnd)
            return false;

        uintptr_t fn = *(const uintptr_t*)(vtable + CLOCK_HOUR);

        if (fn < g_base || fn >= g_imageEnd)
            return false;

        float hour = ((HourFn)fn)(clock);

        if (!(hour >= 0.0f && hour <= 24.0f))
            return false;

        *out = hour;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// Milliseconds from an earlier tick to a later one; never the huge number an unsigned
// difference gives when the "earlier" one was written by another thread a moment after.
static LONG TicksSince(DWORD now, LONG earlier)
{
    LONG passed = (LONG)(now - (DWORD)earlier);
    return passed > 0 ? passed : 0;
}

static bool WorldRunning(DWORD asked)
{
    LONG sampled = g_clockSampledAt;
    DWORD now = asked;

    // One thread at a time, a few times a second.
    if ((!sampled || TicksSince(asked, sampled) >= (LONG)CLOCK_EVERY_MS) && InterlockedCompareExchange(&g_clockSampledAt, (LONG)(asked ? asked : 1), sampled) == sampled)
    {
        // The time as it is now: this thread may have waited for a lock since it asked.
        now = GetTickCount();
        float hour = 0;

        if (!g_clockFirstTry)
            g_clockFirstTry = now ? now : 1;

        if (!ReadGameHour(&hour))
        {
            // No world (yet, or any more).
            if (g_worldRunning)
                Log("world: the game's clock is gone - the look waits for the next world");

            InterlockedExchange(&g_worldRunning, 0);
            InterlockedExchange(&g_clockStandsSince, (LONG)(now ? now : 1));
            g_clockLast = -1.0f;
            g_clockMoves = 0;
        }
        else
        {
            InterlockedExchange(&g_clockEverValid, 1);
            bool first = g_clockLast < 0;
            float passed = first ? 0 : hour - g_clockLast;

            if (passed < 0)
                passed += 24.0f;

            // 0.00 right after 23.9x is midnight, not a loading screen.
            bool midnight = !first && g_clockLast > 23.5f && hour < 0.5f;
            bool changed = first || hour != g_clockLast;
            g_clockLast = hour;

            if (changed || !g_clockStandsSince)
                InterlockedExchange(&g_clockStandsSince, (LONG)(now ? now : 1));

            DWORD stood = (DWORD)TicksSince(now, g_clockStandsSince);

            if (hour < 0.0005f && !midnight && changed)
            {
                // A loading screen's 0.00.
                if (g_worldRunning)
                    Log("world: the game's clock at 0.00 (a loading screen) - the look waits until it runs again");

                InterlockedExchange(&g_worldRunning, 0);
                g_clockMoves = 0;
            }
            else if (!g_worldRunning && !changed && stood >= (hour < 0.0005f ? CLOCK_STANDS_AT_ZERO_MS : CLOCK_STANDS_MS))
            {
                // Time is stopped here (a story scene, a paused world): the world is there all the same.
                InterlockedExchange(&g_worldRunning, 1);
                Log("world: the game's clock stands at %.2f for %lu s (time is stopped here) - looks are applied from here", hour, stood / 1000);
            }
            else if (!first && passed > 0.5f)
            {
                // A jump (the world's hour after a load, a sleep): counted from here.
                g_clockMoves = 0;
            }
            else if (!first && passed > 0)
            {
                if (g_clockMoves++ == 0)
                    g_clockMovedSince = now;

                if (!g_worldRunning && g_clockMoves >= 2 && TicksSince(now, (LONG)g_clockMovedSince) >= (LONG)CLOCK_RUNS_MS)
                {
                    InterlockedExchange(&g_worldRunning, 1);
                    Log("world: the game's clock runs (%.2f) - looks are applied from here", hour);
                }
            }
        }
    }

    if (g_worldRunning)
        return true;

    // No clock on this game build: as before, by the timers alone.
    if (!g_clockEverValid && g_clockFirstTry && TicksSince(GetTickCount(), (LONG)g_clockFirstTry) >= (LONG)CLOCK_NONE_MS)
    {
        if (InterlockedExchange(&g_clockNoneLogged, 1) == 0)
            Log("world: the game's clock was not found - looks are applied by the timers alone");

        return true;
    }

    return false;
}

static void KeepRebuild(uintptr_t controller)
{
    for (int i = 0; i < KEPT_MAX; ++i)
        if (g_keptRebuild[i] == controller)
            return;

    for (int i = 0; i < KEPT_MAX; ++i)
        if (!g_keptRebuild[i] && InterlockedCompareExchangePointer((PVOID volatile*)&g_keptRebuild[i], (PVOID)controller, NULL) == NULL)
            return;

    g_keptRebuild[0] = controller;      // full: the oldest place
}

static void DropKeptRebuild(uintptr_t controller)
{
    for (int i = 0; i < KEPT_MAX; ++i)
        if (g_keptRebuild[i] == controller)
            InterlockedCompareExchangePointer((PVOID volatile*)&g_keptRebuild[i], NULL, (PVOID)controller);
}

// ---------------------------------------------------------------------------
// Rebuilds are done on the game's main thread. Since the game update of
// 2026-11-13 a rebuild of a character whose skeleton has a variation (Face Shape,
// Body Shape, the game's own head and body shapes) not built before starts a
// "VariantSkeletonAsyncBuildTask" and waits for it. The game rebuilds only from
// its barber, on its main thread, where the wait runs the main thread's work
// itself. CC rebuilt in the character's update, a job the main thread waits for:
// there the task never ran, and the game stopped for good (players' games froze a
// moment after loading in with a Face Shape, 2026-11-13; the loading screen that
// never ended was the same). So a rebuild is kept, and a message posted to the
// game's main thread has it done there, between two frames. Without that thread
// (not found in 20 s), rebuilds go as before.
// ---------------------------------------------------------------------------

static bool PostKeptRebuilds();         // false: the game's main thread is not known (yet)
static bool WindowGivenUp();

// Rebuild with the holder the game uses for this controller; without one yet
// (the game has not rebuilt it), nothing is rebuilt. Off the game's main
// thread, or without the thread's render context, it is kept for later.
static void RebuildController(uintptr_t controller)
{
    uintptr_t holder = HolderOf(controller);

    if (!holder)
    {
        if (InterlockedIncrement(&g_holderMissingLogged) <= 5)
            Log("rebuild: no holder known yet for controller %016llX - not rebuilt", (unsigned long long)controller);

        return;
    }

    int slot = -1;

    if (!WorldRunning(GetTickCount()))
    {
        KeepRebuild(controller);

        if (InterlockedIncrement(&g_worldWaitLogged) <= 5)
            Log("rebuild: the world is not running yet - controller %016llX rebuilt later", (unsigned long long)controller);

        return;
    }

    // The game's main thread does it, as it takes its messages (between two frames, never
    // inside a character's update - on whichever thread that runs).
    if (!WindowGivenUp())
    {
        KeepRebuild(controller);
        PostKeptRebuilds();
        return;
    }

    if (!RenderContextReady(&slot))
    {
        KeepRebuild(controller);

        if (InterlockedIncrement(&g_contextWaitLogged) <= 5)
            Log("rebuild: the game's render context for this thread (slot %d) is not ready - controller %016llX rebuilt later",
                slot, (unsigned long long)controller);

        return;
    }

    DropKeptRebuild(controller);
    g_originalRebuild(controller, holder);
}

// A kept rebuild: asked of the game's main thread again at each update of the
// character (without the game's window: done here, once the thread's render
// context is there).
static void RetryKeptRebuild(uintptr_t controller)
{
    bool kept = false;

    for (int i = 0; i < KEPT_MAX && !kept; ++i)
        kept = g_keptRebuild[i] == controller;

    if (!kept)
        return;

    if (!WindowGivenUp())
    {
        PostKeptRebuilds();
        return;
    }

    int slot = -1;

    if (!WorldRunning(GetTickCount()) || !RenderContextReady(&slot))
        return;

    uintptr_t holder = HolderOf(controller);
    DropKeptRebuild(controller);

    if (!holder)
        return;

    g_originalRebuild(controller, holder);

    if (InterlockedIncrement(&g_contextDoneLogged) <= 5)
        Log("rebuild: a kept rebuild done for controller %016llX (slot %d)", (unsigned long long)controller, slot);
}
static SlotFn g_originalSlot = NULL;

// ---------------------------------------------------------------------------
// Desired look, one per character
// ---------------------------------------------------------------------------

static SRWLOCK g_desiredLock = SRWLOCK_INIT;
static Appearance g_desired[CHARACTER_COUNT] = {};
static AppearanceMask g_mask[CHARACTER_COUNT] = {};
static volatile LONG g_desiredVersion[CHARACTER_COUNT] = { 1, 1, 1 };

static bool ValidCharacter(int ch)
{
    return ch >= 0 && ch < CHARACTER_COUNT;
}

void GameSetDecoration(int ch, int index, uint8_t value)
{
    if (!ValidCharacter(ch) || index < 0 || index >= DECORATION_COUNT)
        return;

    AcquireSRWLockExclusive(&g_desiredLock);
    g_desired[ch].decoration[index] = value;
    g_mask[ch].decoration[index] = true;
    ReleaseSRWLockExclusive(&g_desiredLock);
    InterlockedIncrement(&g_desiredVersion[ch]);
}

void GameSetMesh(int ch, int slot, uint8_t option)
{
    if (!ValidCharacter(ch) || slot < 0 || slot >= MESH_SLOT_COUNT)
        return;

    AcquireSRWLockExclusive(&g_desiredLock);
    g_desired[ch].mesh[slot] = option;
    g_mask[ch].mesh[slot] = true;
    ReleaseSRWLockExclusive(&g_desiredLock);
    InterlockedIncrement(&g_desiredVersion[ch]);
}

void GameSetDesired(int ch, const Appearance& values, const AppearanceMask& mask)
{
    if (!ValidCharacter(ch))
        return;

    AcquireSRWLockExclusive(&g_desiredLock);
    g_desired[ch] = values;
    g_mask[ch] = mask;
    ReleaseSRWLockExclusive(&g_desiredLock);
    InterlockedIncrement(&g_desiredVersion[ch]);
}

void GameGetDesired(int ch, Appearance* values, AppearanceMask* mask)
{
    if (!ValidCharacter(ch))
    {
        *values = {};
        *mask = {};
        return;
    }

    AcquireSRWLockShared(&g_desiredLock);
    *values = g_desired[ch];
    *mask = g_mask[ch];
    ReleaseSRWLockShared(&g_desiredLock);
}

// ---------------------------------------------------------------------------
// Safe memory access (game objects can be freed at any time)
// ---------------------------------------------------------------------------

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

// Reads a {pointer, uint32 count} array header at object + offset.
static bool ReadArrayHeader(uintptr_t object, size_t offset, uintptr_t* data, uint32_t* count)
{
    uint64_t header[2];

    if (!SafeRead(object + offset, header, sizeof(header)) || !header[0])
        return false;

    *data = (uintptr_t)header[0];
    *count = (uint32_t)(header[1] & 0xFFFFFFFF);
    return true;
}

// Oongka's controller has no appearance values (the game gives him none):
// only his meshes can change.
static bool HasDecorations(uintptr_t controller)
{
    uintptr_t decoration;
    uint32_t count;
    return ReadArrayHeader(controller, 0xB0, &decoration, &count) && count == DECORATION_COUNT;
}

// Reads the mesh choices and, if the controller has them, the appearance
// values (left at 0 otherwise).
static bool ReadLook(uintptr_t controller, Appearance* out)
{
    uintptr_t mesh, decoration;
    uint32_t meshCount, decorationCount;

    if (!ReadArrayHeader(controller, 0xA0, &mesh, &meshCount) || meshCount != MESH_SLOT_COUNT)
        return false;

    memset(out->decoration, 0, sizeof(out->decoration));

    if (ReadArrayHeader(controller, 0xB0, &decoration, &decorationCount) && decorationCount == DECORATION_COUNT &&
        !SafeRead(decoration, out->decoration, DECORATION_COUNT))
        return false;

    return SafeRead(mesh, out->mesh, MESH_SLOT_COUNT);
}

static uint32_t ReadMeshOptionCount(uintptr_t controller, int slot)
{
    // The controller's CustomizationMeshParamData (layout since the 2026-10-30
    // update): +0x48 the slots, +0x50 their number; a slot is 0xC0 bytes, its
    // options counted at +0xB8 (+0x88: those shown at the barber).
    uint64_t table = 0, slots = 0;
    uint32_t slotCount = 0, options = 0;

    if (!SafeRead(controller + 0x128, &table, sizeof(table)) || !table)
        return 0;

    if (!SafeRead((uintptr_t)table + 0x50, &slotCount, sizeof(slotCount)) || (uint32_t)slot >= slotCount)
        return 0;

    if (!SafeRead((uintptr_t)table + 0x48, &slots, sizeof(slots)) || !slots)
        return 0;

    SafeRead((uintptr_t)slots + slot * 0xC0 + 0xB8, &options, sizeof(options));
    return options;
}

static int CharacterOf(uintptr_t controller, uint32_t* count);

// Whether the controller's customization file (+0x68: its path first) is one a
// hero can be built with. NPCs sharing a hero's mesh list have their own:
// cd_npc_south/..., cd_mon/..., cd_pc/cd_phm_yann_...
static bool HasHeroCustomization(uintptr_t controller)
{
    static const char* const FILES[] = { "/cd_pc/cd_phm_macduff_customization.", "/cd_pc/cd_phw_damian_customization.", "/cd_pc/cd_phm_oongka_customization." };
    uintptr_t file = 0, path = 0;
    char text[100] = {};

    if (!SafeRead(controller + 0x68, &file, sizeof(file)) || !file || !SafeRead(file, &path, sizeof(path)) || !path ||
        !SafeRead(path, text, sizeof(text) - 1))
        return false;

    for (const char* name : FILES)
        if (strstr(text, name))
            return true;

    return false;
}

// The player characters' controllers (and preview copies of them, such as the
// barber's) are the ones with a real mesh list: 16 entries, body slot in use -
// or, for Damiane and Oongka, whose body comes from their base character file
// (body "none"), a mesh list the package marked as theirs.
static bool IsPlayerLike(uintptr_t controller)
{
    uint64_t vtable = 0;

    if (!SafeRead(controller, &vtable, sizeof(vtable)) || vtable != g_controllerVtable)
        return false;

    uintptr_t mesh = 0;
    uint32_t count = 0;
    uint8_t body = 0xFF;
    uint32_t marker = 0;

    // Before his first barber visit Oongka has no mesh list either (since the
    // 2026-10-30 update). Only he is told this way: thousands of NPCs without
    // one share Kliff's and Damiane's lists. In a new game Kliff and Damiane have
    // none either; they are told by their customization file (the Barber edition
    // has no need: the barber gives them the list).
    if (SafeRead(controller + 0xA8, &count, sizeof(count)) && count == 0)
    {
        int ch = CharacterOf(controller, &marker);
        return ch == CHAR_OONGKA || (!CC_BARBER && ch >= 0 && HasHeroCustomization(controller));
    }

    if (!ReadArrayHeader(controller, 0xA0, &mesh, &count) || count != MESH_SLOT_COUNT)
        return false;

    if (!SafeRead(mesh, &body, 1))
        return false;

    return body != 0xFF || CharacterOf(controller, &marker) >= 0;
}

// ---------------------------------------------------------------------------
// Whose controller: the package gives each character's mesh list a different
// number of hidden options in the marker slot (Kliff +0, Damiane +1, Oongka +2).
// ---------------------------------------------------------------------------

static int g_markerSlot = -1;
static uint32_t g_markerBase = 0;

void GameSetMarker(int slot, uint32_t kliffCount)
{
    g_markerSlot = slot;
    g_markerBase = kliffCount;
}

static int CharacterOf(uintptr_t controller, uint32_t* count)
{
    *count = g_markerSlot >= 0 ? ReadMeshOptionCount(controller, g_markerSlot) : 0;

    if (g_markerSlot < 0 || *count < g_markerBase || *count >= g_markerBase + CHARACTER_COUNT)
        return -1;

    return (int)(*count - g_markerBase);
}

// ---------------------------------------------------------------------------
// Player tracking
// ---------------------------------------------------------------------------

// Controllers seen by the hook are classified once and remembered; the table
// is cleared every few seconds so reused addresses are classified again.
static const int SEEN_SIZE = 2048;
static uintptr_t g_seen[SEEN_SIZE];
static uint8_t g_seenPlayer[SEEN_SIZE];
#if CC_RESEARCH
// The last player-like controller seen, known or not: the research commands
// use it when the mod's package is not mounted (no character is known then).
static volatile uintptr_t g_researchPlayerLike = 0;
// Damiane's without the package: a full mesh list with no body (her file gives it).
static volatile uintptr_t g_researchNoBody = 0;
#endif
static DWORD g_seenCleared = 0;

struct Tracked
{
    uintptr_t controller;
    int character;
    DWORD firstSeen;
    DWORD lastSeen;         // last game update of this controller
    DWORD lastCheck;
    LONG appliedVersion;
    DWORD meshChangedAt;
    int recolorStep;        // next entry of RECOLOR_DELAYS_MS, or -1 when done
    bool valuesTried;       // CreateValues attempted
    bool irisSizeChecked;   // the iris size from before the 2026-10-30 update was looked at
    bool noValuesNoted;     // "waiting for appearance values" logged
    DWORD valuesCreatedAt;  // nothing else is changed for a while after
    LONG updates;           // game updates seen (diagnostics)
    LONG busy;              // updates skipped because another thread was applying
    LONG applied;           // times the look was checked and applied
    bool preview;           // a copy made while the character was updated (shop, barber)
    uint8_t firstBeard;     // preview copies: the beard they started with
    bool beardNoted;
    bool shapePending;      // the first head waits for its face shape rebuild
    bool shapeDone;
    uint8_t detailsBack;    // Face Details from before a head switch (it clears slot 5)
    uint8_t detailsHead;    // the head they go back on
    bool detailsKept;       // the head is away: detailsBack holds them
    DWORD detailsUntil;     // the head is back: put back until then
    DWORD detailsPutAt;
    uintptr_t meshList;     // its mesh list and appearance table as first seen: a new
    uintptr_t table;        // controller at a freed one's address has others
    uint8_t snap[0x300];    // research: the controller as last seen while it is built
    DWORD snapAt;
    bool snapped;
};

// Research: while a controller is new, logs which of its 8-byte values change
// and when, to find the moment the game has finished building the character.
// Off in releases (a new controller's changes fill the log).
static const bool RESEARCH_LOG = false;
static const DWORD BUILD_WATCH_MS = 6000, BUILD_WATCH_STEP_MS = 100;

static void WatchBuild(uintptr_t controller, Tracked* t, DWORD now)
{
    if (now - t->firstSeen > BUILD_WATCH_MS || (t->snapped && now - t->snapAt < BUILD_WATCH_STEP_MS))
        return;

    uint8_t current[sizeof(t->snap)];

    if (!SafeRead(controller, current, sizeof(current)))
        return;

    if (!t->snapped)
    {
        Log("build watch %S %016llX: first seen", CHARACTER_NAMES[t->character], (unsigned long long)controller);
    }
    else
    {
        int logged = 0;

        for (size_t off = 0; off < sizeof(current) && logged < 12; off += 8)
        {
            uint64_t before = *(uint64_t*)(t->snap + off), after = *(uint64_t*)(current + off);

            if (before != after)
            {
                Log("build watch %S +%lu ms: +0x%03zX %016llX -> %016llX", CHARACTER_NAMES[t->character], now - t->firstSeen, off,
                    (unsigned long long)before, (unsigned long long)after);
                ++logged;
            }
        }
    }

    memcpy(t->snap, current, sizeof(current));
    t->snapAt = now;
    t->snapped = true;
}

static const int MAX_TRACKED = 8;
static const DWORD PREVIEW_OWNER_ACTIVE_MS = 500;
static Tracked g_tracked[MAX_TRACKED];
static SRWLOCK g_trackedLock = SRWLOCK_INIT;

// A preview copy (barber, shop fitting) the game is building, or showing. A
// head switched on a character in the world meanwhile froze the game (Damiane's
// head from the load rebuilt as the barber opened, 2026-11-03): it waits.
static const DWORD PREVIEW_BUILD_MS = 5000;
static const DWORD PREVIEW_SHOWN_MS = 2000;

static bool PreviewNear(DWORD now, DWORD sinceFirst, DWORD sinceLast)
{
    for (int i = 0; i < MAX_TRACKED; ++i)
        if (g_tracked[i].controller && g_tracked[i].preview &&
            (now - g_tracked[i].firstSeen < sinceFirst || now - g_tracked[i].lastSeen < sinceLast))
            return true;

    return false;
}
static bool g_warnedUnknown = false;
static volatile bool g_unknownWithoutMarker = false;   // a character without the package's marker options was seen
static volatile bool g_anyKnown = false;               // Kliff, Damiane or Oongka was recognised at least once

// What tells one controller from another made later at its address: its mesh
// list and appearance table (0 while the game has not made them).
static void IdentityOf(uintptr_t controller, uintptr_t* meshList, uintptr_t* table)
{
    uint32_t count;
    *meshList = *table = 0;

    if (!ReadArrayHeader(controller, 0xA0, meshList, &count))
        *meshList = 0;

    SafeRead(controller + APPEARANCE_TABLE, table, sizeof(*table));
}

// Returns false if the controller belongs to no known character.
static bool Track(uintptr_t controller, DWORD now)
{
    uint32_t count = 0;
    int character = CharacterOf(controller, &count);

    if (character < 0)
    {
        if (count == 0)
            g_unknownWithoutMarker = true;

        if (!g_warnedUnknown)
        {
            g_warnedUnknown = true;
            Log("a character with %u marker options is not Kliff, Damiane or Oongka (expected %u-%u) - is the mod package mounted?",
                count, g_markerBase, g_markerBase + CHARACTER_COUNT - 1);
        }
        return false;
    }

    g_anyKnown = true;

    AcquireSRWLockExclusive(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        if (g_tracked[i].controller == controller)
        {
            ReleaseSRWLockExclusive(&g_trackedLock);
            return true;
        }
    }

    // A preview copy (shop fitting, barber) is made while the character's own
    // controller is still updated; a new character after loading a save or
    // an area is made once the old one has stopped. Decided once, here: while
    // a shop or the barber is open the character's own controller may pause.
    bool preview = false;

    for (int i = 0; i < MAX_TRACKED; ++i)
        if (g_tracked[i].controller && g_tracked[i].character == character && now - g_tracked[i].lastSeen < PREVIEW_OWNER_ACTIVE_MS)
            preview = true;

    // A free slot, or else the one the game has not updated for longest:
    // characters from earlier loads are gone and never updated again.
    int slot = 0;

    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        if (!g_tracked[i].controller)
        {
            slot = i;
            break;
        }

        if (g_tracked[i].lastSeen < g_tracked[slot].lastSeen)
            slot = i;
    }

    g_tracked[slot] = {};
    g_tracked[slot].controller = controller;
    g_tracked[slot].character = character;
    g_tracked[slot].firstSeen = now;
    g_tracked[slot].lastSeen = now;
    g_tracked[slot].recolorStep = -1;
    g_tracked[slot].preview = preview;
    IdentityOf(controller, &g_tracked[slot].meshList, &g_tracked[slot].table);
    Log("%S found: controller %016llX%s", CHARACTER_NAMES[character], (unsigned long long)controller,
        preview ? " (preview copy)" : "");

    // A character of the world appears: most often a world loading (from play
    // too, where the clock ran until then). The clock has to be seen running
    // again from here before their look is touched.
    if (!preview)
    {
        if (InterlockedExchange(&g_worldRunning, 0))
            g_clockMoves = 0;

        DWORD at = GetTickCount();
        InterlockedExchange(&g_clockStandsSince, (LONG)(at ? at : 1));
    }

    // Research: the controller's two other arrays (+0x80, +0x90) - one may
    // hold the bone values (since the 2026-10-30 update the game's bone list,
    // boneparam_example_new.xml, is the eyeballs' scale, rotation, position).
    for (size_t offset = 0x80; offset <= 0x90 && !preview; offset += 0x10)
    {
        uintptr_t data;
        uint32_t count;
        uint8_t first[24] = {};

        if (ReadArrayHeader(controller, offset, &data, &count) && SafeRead(data, first, sizeof(first)))
            Log("  array +0x%zX: %u entries, first bytes %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X "
                "%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X", offset, count, first[0], first[1], first[2],
                first[3], first[4], first[5], first[6], first[7], first[8], first[9], first[10], first[11], first[12],
                first[13], first[14], first[15], first[16], first[17], first[18], first[19], first[20], first[21], first[22],
                first[23]);
        else
            Log("  array +0x%zX: empty", offset);
    }

    ReleaseSRWLockExclusive(&g_trackedLock);
    return true;
}

static void Untrack(uintptr_t controller)
{
    DropKeptRebuild(controller);
    AcquireSRWLockExclusive(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        if (g_tracked[i].controller == controller)
        {
            Log("%S gone: controller %016llX", CHARACTER_NAMES[g_tracked[i].character], (unsigned long long)controller);
            g_tracked[i] = {};
        }
    }

    ReleaseSRWLockExclusive(&g_trackedLock);
    ForgetHolder(controller);
#if CC_BARBER
    ForgetBarberAsk(controller);
#endif
}

// Another controller made at a tracked one's address (the game frees them
// and makes new ones, for a load, a rechallenge, the barber's copies): another
// character, or a mesh list and an appearance table both other than the ones
// first seen. Kept, it took the old one's character and its settling time.
static bool AddressReused(uintptr_t controller, Tracked* t)
{
    uint32_t count = 0;
    int character = CharacterOf(controller, &count);
    uintptr_t meshList, table;
    IdentityOf(controller, &meshList, &table);

    if (character >= 0 && character != t->character)
        return true;

    if (t->meshList && meshList && t->meshList != meshList && t->table && table && t->table != table)
        return true;

    // Made only after the controller was first seen.
    if (!t->meshList)
        t->meshList = meshList;

    if (!t->table)
        t->table = table;

    return false;
}

// A character's own controller: of the ones the game is still updating, the
// one alive the longest (preview copies such as the barber's come and go).
static uintptr_t MainFor(int ch)
{
    uintptr_t best = 0;
    DWORD bestSeen = 0;
    DWORD now = GetTickCount();

    AcquireSRWLockShared(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        if (!g_tracked[i].controller || g_tracked[i].character != ch || now - g_tracked[i].lastSeen > 3000)
            continue;

        if (!best || g_tracked[i].firstSeen < bestSeen)
        {
            best = g_tracked[i].controller;
            bestSeen = g_tracked[i].firstSeen;
        }
    }

    ReleaseSRWLockShared(&g_trackedLock);
    return best;
}

uintptr_t GameController(int ch)
{
    return ValidCharacter(ch) ? MainFor(ch) : 0;
}

void GameRebuild(int ch)
{
    uintptr_t controller = ValidCharacter(ch) ? MainFor(ch) : 0;

    if (controller)
        RebuildController(controller);
}

static volatile LONG g_rebuildWanted[CHARACTER_COUNT];
static const DWORD REBUILD_QUIET_MS = 200;

void GameRequestRebuild(int ch)
{
    if (ValidCharacter(ch))
        InterlockedExchange(&g_rebuildWanted[ch], (LONG)(GetTickCount() | 1));
}

int GameCharacterOfController(uintptr_t controller)
{
    uint32_t count = 0;
    return CharacterOf(controller, &count);
}

uintptr_t GameMainController()
{
    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
    {
        uintptr_t c = MainFor(ch);

        if (c)
            return c;
    }

    return 0;
}

bool GameCharacterHasValues(int ch)
{
    uintptr_t controller = ValidCharacter(ch) ? MainFor(ch) : 0;
    return !controller || HasDecorations(controller);
}

bool GamePackageMissing()
{
    return g_unknownWithoutMarker && !g_anyKnown;
}

bool GameCharacterPresent(int ch)
{
    return ValidCharacter(ch) && MainFor(ch) != 0;
}

bool GameReadAppearance(int ch, Appearance* out)
{
    uintptr_t controller = ValidCharacter(ch) ? MainFor(ch) : 0;
    return controller && ReadLook(controller, out);
}

uint32_t GameMeshOptionCount(int ch, int slot)
{
    uintptr_t controller = ValidCharacter(ch) ? MainFor(ch) : 0;
    return controller ? ReadMeshOptionCount(controller, slot) : 0;
}

// ---------------------------------------------------------------------------
// Applying the desired look (runs on a game thread)
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Appearance values for characters that have none yet
// ---------------------------------------------------------------------------
//
// The game creates a character's appearance values on their first barber
// visit (Oongka has none until then). The plugin does the same: it grows the
// value array with the game's own byte-array function (so the game can free
// it normally), fills in the character's starting values and sets the count.

// GrowBytes(vector, capacity): {BYTE* data, uint32 count, uint32 capacity}.
typedef bool(__fastcall* GrowBytesFn)(uintptr_t vector, uint32_t capacity);

static uint8_t g_startValues[CHARACTER_COUNT][DECORATION_COUNT];
static bool g_startKnown[CHARACTER_COUNT] = {};

// Values are created once the editor has been opened for the character, or
// on their own well after the character appeared when a look was saved for
// them: created at once, they were made while some players' games were still
// on the loading screen, and the rebuild crashed the game. Without values the
// game shows the saved head without its face shape and nothing of the look.
static volatile LONG g_valuesWanted[CHARACTER_COUNT];
static const DWORD AUTO_VALUES_MS = 45000;

static bool HasSavedLook(int ch)
{
    Appearance desired;
    AppearanceMask mask;
    GameGetDesired(ch, &desired, &mask);

    for (int i = 0; i < MESH_SLOT_COUNT; ++i)
        if (mask.mesh[i])
            return true;

    for (int i = 0; i < DECORATION_COUNT; ++i)
        if (mask.decoration[i])
            return true;

    return false;
}

void GameRequestValues(int ch)
{
    if (ValidCharacter(ch))
        InterlockedExchange(&g_valuesWanted[ch], 1);
}

void GameSetStartValues(int ch, const uint8_t* values)
{
    if (!ValidCharacter(ch))
        return;

    memcpy(g_startValues[ch], values, DECORATION_COUNT);
    g_startKnown[ch] = true;
}

static bool CreateValues(uintptr_t controller, int ch)
{
    uint64_t table = 0;
    uint32_t params = 0;

    if (!g_startKnown[ch] || !SafeRead(controller + 0x130, &table, sizeof(table)) || !table ||
        !SafeRead((uintptr_t)table + 0x50, &params, sizeof(params)) || params < DECORATION_COUNT)
    {
        Log("%S: cannot create appearance values (no parameter table)", CHARACTER_NAMES[ch]);
        return false;
    }

    uintptr_t vector = controller + 0xB0;
    uint64_t header[2];

    if (!SafeRead(vector, header, sizeof(header)) || header[0])
        return false;

    if (!AddressOf(ADDR_GROWBYTES))
        return false;

    // No mesh list yet either (Oongka): every slot "none", as in his file.
    uintptr_t meshVector = controller + 0xA0;
    uint64_t meshHeader[2];

    if (SafeRead(meshVector, meshHeader, sizeof(meshHeader)) && !meshHeader[0])
    {
        ((GrowBytesFn)AddressOf(ADDR_GROWBYTES))(meshVector, MESH_SLOT_COUNT);
        uintptr_t meshes = 0;

        if (!SafeRead(meshVector, &meshes, sizeof(meshes)) || !meshes)
        {
            Log("%S: could not create a mesh list", CHARACTER_NAMES[ch]);
            return false;
        }

        memset((void*)meshes, MESH_NONE, MESH_SLOT_COUNT);
        *(uint32_t*)(meshVector + 8) = MESH_SLOT_COUNT;
        Log("%S: created a mesh list (%d slots), as a barber visit does", CHARACTER_NAMES[ch], MESH_SLOT_COUNT);
    }

    ((GrowBytesFn)AddressOf(ADDR_GROWBYTES))(vector, DECORATION_COUNT);

    uintptr_t data = 0;
    uint32_t count = 0;

    if (!SafeRead(vector, &data, sizeof(data)) || !data)
    {
        Log("%S: could not create appearance values", CHARACTER_NAMES[ch]);
        return false;
    }

    memcpy((void*)data, g_startValues[ch], DECORATION_COUNT);
    *(uint32_t*)(vector + 8) = DECORATION_COUNT;
    SafeRead(vector + 8, &count, sizeof(count));
    Log("%S: created appearance values (%u), as a barber visit does", CHARACTER_NAMES[ch], count);
    return true;
}

static const DWORD CHECK_INTERVAL_MS = 1000;
static const DWORD SETTLE_MIN_MS = 5000;    // everyone, after appearing
static const DWORD SETTLE_MS = 15000;       // characters without appearance values
static const DWORD VALUES_SETTLE_MS = 1000;    // after creating a character's values
static const DWORD PREVIEW_SETTLE_MS = 300; // preview copies (shop fitting, barber); 4 ms crashed the barber,
                                            // the game processes their build list by about 0.3 s
static const LONG PREVIEW_SETTLE_UPDATES = 20;  // and as many game updates of the copy
static const DWORD PREVIEW_AFTER_BUILD_MS = 400;    // and this long after the game's own Rebuild of it
static volatile LONG g_applying = 0;

// ---------------------------------------------------------------------------
// The game's main thread (see RebuildController). A message posted to the
// thread reaches a hook on its message queue (WH_GETMESSAGE) as the game takes
// its messages, between two frames: there the kept rebuilds are done. A queue
// hook, not the window's procedure: other plugins take over the window's
// procedure too, and one that puts an older one back would drop ours for good.
// The thread is the one the game itself calls its main thread (its id stands in
// a global next to the render context check); on a build where that is not
// found, the thread of the process's largest window.
// ---------------------------------------------------------------------------

static const DWORD THREAD_SEARCH_EVERY_MS = 1000, THREAD_GIVE_UP_MS = 20000, REBUILD_SEEN_MS = 1000, REBUILD_POST_AGAIN_MS = 500;
static HHOOK g_mainHook = NULL;
static UINT g_rebuildMessage = 0;
static volatile LONG g_mainThread = 0;      // the thread the hook is on, 0 until found
static volatile LONG g_rebuildPosted = 0, g_rebuildPostedAt = 0, g_windowGivenUp = 0, g_threadSearchedAt = 0, g_threadFirstSearch = 0;
static volatile LONG g_mainRebuildLogged = 0, g_mainSkipLogged = 0;
static volatile LONG g_rebuildFirstUnanswered = 0, g_hookRenewed = 0;     // the first message since the last one answered

static HWND volatile g_postWindow = NULL;    // a window of the main thread: the message is posted to it

struct WindowSearch
{
    HWND window;
    long area;
    DWORD thread;       // only this thread's windows, 0: any thread's
};

static BOOL CALLBACK FindGameWindowProc(HWND hwnd, LPARAM param)
{
    WindowSearch* best = (WindowSearch*)param;
    DWORD pid = 0;
    RECT r;
    DWORD thread = GetWindowThreadProcessId(hwnd, &pid);

    if (pid != GetCurrentProcessId() || (best->thread && thread != best->thread) || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER) ||
        !GetClientRect(hwnd, &r))
        return TRUE;

    long area = (r.right - r.left) * (r.bottom - r.top);

    if (!best->window || area > best->area)
    {
        best->window = hwnd;
        best->area = area;
    }

    return TRUE;
}

static DWORD GameMainThreadId()
{
    DWORD id = 0;

    if (g_mainThreadIdAt)
        SafeRead(g_mainThreadIdAt, &id, sizeof(id));

    return id;
}

// A tracked controller: 1 still one and updated a moment ago, 0 not updated lately (it
// waits), -1 gone.
static int ControllerAlive(uintptr_t controller, DWORD now)
{
    int state = -1;
    uintptr_t vtable = 0;

    AcquireSRWLockShared(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED; ++i)
        if (g_tracked[i].controller == controller)
            state = TicksSince(now, (LONG)g_tracked[i].lastSeen) < (LONG)REBUILD_SEEN_MS ? 1 : 0;

    ReleaseSRWLockShared(&g_trackedLock);

    if (state >= 0 && (!SafeRead(controller, &vtable, sizeof(vtable)) || vtable != g_controllerVtable))
        state = -1;

    return state;
}

// On the game's main thread: the kept rebuilds.
static void RunKeptRebuilds()
{
    InterlockedExchange(&g_rebuildPosted, 0);
    DWORD now = GetTickCount();
    InterlockedExchange(&g_rebuildFirstUnanswered, 0);
    int slot = -1;

    // Not now: asked again at the characters' next update.
    if (!WorldRunning(now) || !RenderContextReady(&slot))
    {
        if (InterlockedIncrement(&g_mainSkipLogged) <= 3)
            Log("rebuild: not now on the game's main thread (world %d, render context slot %d) - asked again", (int)WorldRunning(now), slot);

        return;
    }

    if (InterlockedCompareExchange(&g_applying, 1, 0) != 0)
        return;

    for (int i = 0; i < KEPT_MAX; ++i)
    {
        uintptr_t controller = g_keptRebuild[i];

        if (!controller)
            continue;

        int alive = ControllerAlive(controller, now);

        // Not updated lately (the game paused it): asked again at its next update.
        if (alive == 0)
            continue;

        DropKeptRebuild(controller);
        uintptr_t holder = alive > 0 ? HolderOf(controller) : 0;

        if (!holder)
        {
            Log("rebuild: controller %016llX is gone (or has no holder) - not rebuilt", (unsigned long long)controller);
            continue;
        }

        g_originalRebuild(controller, holder);

        if (InterlockedIncrement(&g_mainRebuildLogged) <= 10)
            Log("rebuild: controller %016llX rebuilt on the game's main thread", (unsigned long long)controller);
    }

    InterlockedExchange(&g_applying, 0);
}

// The main thread's messages as it takes them off its queue.
static LRESULT CALLBACK MainThreadMessage(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && (wParam & PM_REMOVE) && lParam)
    {
        const MSG* msg = (const MSG*)lParam;

        if (g_rebuildMessage && msg->message == g_rebuildMessage)
            RunKeptRebuilds();
    }

    return CallNextHookEx(NULL, code, wParam, lParam);
}

// The game's main thread, looked for once a second until its queue is hooked (20 s at
// most). Called from the plugin's own thread only: Windows takes a hook away when the
// thread that put it on ends, and the game's job threads may.
static void FindMainThread()
{
    DWORD now = GetTickCount();

    if (g_mainThread || g_windowGivenUp || (g_threadSearchedAt && TicksSince(now, g_threadSearchedAt) < (LONG)THREAD_SEARCH_EVERY_MS))
        return;

    g_threadSearchedAt = (LONG)(now ? now : 1);

    // Given up only when a rebuild has waited 20 s for it: as the game starts, its main
    // thread is not named yet and its window not shown.
    bool waiting = false;

    for (int i = 0; i < KEPT_MAX && !waiting; ++i)
        waiting = g_keptRebuild[i] != 0;

    if (waiting && !g_threadFirstSearch)
        g_threadFirstSearch = (LONG)(now ? now : 1);

    if (!g_rebuildMessage)
        g_rebuildMessage = RegisterWindowMessageW(L"CharacterCreatorEnhanced.Rebuild");

    // The thread the game names its main one; if that cannot be hooked (or is not known on
    // this build), the thread of the game's window.
    WindowSearch best = {};
    EnumWindows(FindGameWindowProc, (LPARAM)&best);
    DWORD candidates[2] = { GameMainThreadId(), best.window ? GetWindowThreadProcessId(best.window, NULL) : 0 };

    for (int i = 0; i < 2 && !g_mainThread && g_rebuildMessage; ++i)
    {
        DWORD thread = candidates[i];

        if (!thread || thread == GetCurrentThreadId() || (i == 1 && thread == candidates[0]))
            continue;

        // A hook in this process, on that one thread: no module is given.
        g_mainHook = SetWindowsHookExW(WH_GETMESSAGE, MainThreadMessage, NULL, thread);

        if (g_mainHook)
        {
            WindowSearch own = {};
            own.thread = thread;
            EnumWindows(FindGameWindowProc, (LPARAM)&own);
            g_postWindow = own.window;
            InterlockedExchange(&g_mainThread, (LONG)thread);
            Log("rebuild: rebuilds are done on the game's main thread %lu (%s)", thread,
                i == 0 ? "the thread the game names" : "the thread of the game's window");
        }
        else if (InterlockedIncrement(&g_mainSkipLogged) <= 3)
        {
            Log("rebuild: thread %lu could not be hooked (error %lu)", thread, GetLastError());
        }
    }

    if (!g_mainThread && g_threadFirstSearch && TicksSince(now, g_threadFirstSearch) >= (LONG)THREAD_GIVE_UP_MS)
    {
        InterlockedExchange(&g_windowGivenUp, 1);
        Log("rebuild: the game's main thread was not found - rebuilds go on the game's update threads as before");
    }
}

// From the plugin's own thread, a few times a second: the hook is put on once the game
// has its main thread, and put on again if kept rebuilds stay unanswered for 5 s while
// the world runs (the hook was lost).
void GameMainThreadPoll()
{
    static const DWORD UNANSWERED_MS = 5000;
    static const LONG RENEW_MAX = 5;

    if (!g_originalRebuild)
        return;

    if (!g_mainThread)
    {
        FindMainThread();
        return;
    }

    DWORD now = GetTickCount();
    LONG first = g_rebuildFirstUnanswered;

    // While a world loads the main thread may take no messages for long: counted in play only.
    if (!g_worldRunning)
    {
        if (first)
            InterlockedExchange(&g_rebuildFirstUnanswered, (LONG)(now ? now : 1));

        return;
    }

    if (!first || TicksSince(now, first) < (LONG)UNANSWERED_MS || g_hookRenewed >= RENEW_MAX)
        return;

    InterlockedIncrement(&g_hookRenewed);
    InterlockedExchange(&g_rebuildFirstUnanswered, (LONG)(now ? now : 1));
    Log("rebuild: the game's main thread has not answered for %lu s - hooking it again", UNANSWERED_MS / 1000);

    if (g_mainHook)
        UnhookWindowsHookEx(g_mainHook);

    g_mainHook = SetWindowsHookExW(WH_GETMESSAGE, MainThreadMessage, NULL, (DWORD)g_mainThread);

    if (!g_mainHook)
    {
        // That thread is gone, or cannot be hooked any more: looked for anew.
        Log("rebuild: thread %ld could not be hooked again (error %lu) - looking for the game's main thread anew", g_mainThread, GetLastError());
        InterlockedExchange(&g_mainThread, 0);
        g_threadFirstSearch = 0;
        g_threadSearchedAt = 0;
        g_postWindow = NULL;
    }
}

static bool PostKeptRebuilds()
{
    // The hook is put on by the plugin's own thread (GameMainThreadPoll).
    if (!g_mainThread)
        return false;

    // One message at a time; a thread message can get lost (a window being dragged, a
    // message box): asked again after half a second.
    DWORD now = GetTickCount();
    LONG posted = g_rebuildPosted;

    if (posted && TicksSince(now, g_rebuildPostedAt) < (LONG)REBUILD_POST_AGAIN_MS)
        return true;

    InterlockedCompareExchange(&g_rebuildFirstUnanswered, (LONG)(now ? now : 1), 0);

    InterlockedExchange(&g_rebuildPostedAt, (LONG)now);
    InterlockedExchange(&g_rebuildPosted, 1);

    // To the game's window (the game may take only its window's messages off the queue);
    // without one, to the thread itself. The hook sees either.
    HWND window = g_postWindow;

    if (!window || !IsWindow(window))
    {
        WindowSearch own = {};
        own.thread = (DWORD)g_mainThread;
        EnumWindows(FindGameWindowProc, (LPARAM)&own);
        g_postWindow = window = own.window;
    }

    if (!(window ? PostMessageW(window, g_rebuildMessage, 0, 0) : PostThreadMessageW((DWORD)g_mainThread, g_rebuildMessage, 0, 0)))
        InterlockedExchange(&g_rebuildPosted, 0);

    return true;
}

static bool WindowGivenUp()
{
    return g_windowGivenUp != 0;
}

// A new mesh (hair, body, head...) loads a moment after the swap and comes
// up with default colours. Chosen values are pushed again at these delays.
// Values alone do not reach a body swapped in while the game loads: its skin
// tone and tattoos come with a rebuild (as after any change), and the one
// after the swap ran before the body was there. From REBUILD_STEP on, the
// character is rebuilt again.
static const DWORD RECOLOR_DELAYS_MS[] = { 800, 2000, 4000, 8000, 15000 };
static const int REBUILD_STEP = 3;
static const int RECOLOR_STEPS = sizeof(RECOLOR_DELAYS_MS) / sizeof(RECOLOR_DELAYS_MS[0]);

// Calls the setter for every chosen value, even ones that already match, so
// freshly loaded meshes pick up their colours. Values set in the game's own
// screens (skin tone, tattoos) are pushed again too: they are not among the
// chosen ones, and a swapped body came up without them until the tattoo
// screen was visited.
static void ReapplyChosenValues(uintptr_t controller, int ch, bool rebuild)
{
    Appearance current;

    if (!HasDecorations(controller) || !ReadLook(controller, &current))
        return;

    Appearance desired;
    AppearanceMask mask;
    GameGetDesired(ch, &desired, &mask);

    int count = 0;

    for (int i = 0; i < DECORATION_COUNT; ++i)
    {
        uint8_t value;

        if (mask.decoration[i])
            value = desired.decoration[i];
        else if (current.decoration[i])
            value = current.decoration[i];
        else
            continue;

        SetDecorationValue(controller, (uint32_t)i, value);
        ++count;
    }

    if (rebuild)
        RebuildController(controller);

    if (count)
        Log("re-applied %d values to %S after a mesh change%s", count, CHARACTER_NAMES[ch], rebuild ? " (rebuilt)" : "");
}

// A preview copy builds itself from a default look for a moment after it
// appears and can add that look's beard after the chosen one was set; a
// woman then shows a moustache. The beard it started with (and the base
// look's, option 0) is swapped for the chosen one again at the follow-up steps.
static void RequeueBeard(uintptr_t controller, Tracked* t)
{
    if (!t->preview || !t->beardNoted)
        return;

    Appearance desired;
    AppearanceMask mask;
    GameGetDesired(t->character, &desired, &mask);

    if (!mask.mesh[MESH_BEARD])
        return;

    uint8_t wanted = desired.mesh[MESH_BEARD];
    uint8_t first[3] = { (uint8_t)MESH_BEARD, t->firstBeard, wanted };
    g_queueMeshChange(controller + 0xF8, first);

    if (t->firstBeard != 0)
    {
        uint8_t base[3] = { (uint8_t)MESH_BEARD, 0, wanted };
        g_queueMeshChange(controller + 0xF8, base);
    }

    uintptr_t mesh;
    uint32_t count;

    if (ReadArrayHeader(controller, 0xA0, &mesh, &count) && (uint32_t)MESH_BEARD < count)
        *(uint8_t*)(mesh + MESH_BEARD) = wanted;

    RebuildController(controller);
    Log("preview: %S's beard swapped again (%d -> %d)", CHARACTER_NAMES[t->character], t->firstBeard, wanted);
}

static const DWORD SHAPE_AFTER_MS = 8000;     // after the last mesh change
static const DWORD SHAPE_SETTLE_MS = 15000;   // after the character appeared

#if CC_BARBER
static PVOID volatile g_barberChanged = NULL;
static const DWORD BARBER_ALIVE_MS = 500;

static PVOID volatile g_barberSwapFor = NULL;
static volatile LONG g_barberSwapOption = 0;

static void BarberWake(uintptr_t controller)
{
    int ch = GameBarberCharacter(controller);

    if (ch >= 0)
        InterlockedIncrement(&g_desiredVersion[ch]);
}

void GameBarberMeshChanged(uintptr_t controller)
{
    InterlockedExchangePointer(&g_barberChanged, (PVOID)controller);
    BarberWake(controller);
}

void GameBarberSwapHead(uintptr_t controller, int option)
{
    InterlockedExchange(&g_barberSwapOption, option);
    InterlockedExchangePointer(&g_barberSwapFor, (PVOID)controller);
    BarberWake(controller);
}

static SRWLOCK g_barberLookLock = SRWLOCK_INIT;

// Asked for, per controller, until the game's thread puts it on: a few at
// once (the barber's copy and the character), so one does not drop another.
struct BarberAsk
{
    uintptr_t controller;
    Appearance look;
    AppearanceMask mask;
};

static const int BARBER_ASKS = 4;
static BarberAsk g_barberAsks[BARBER_ASKS];
static int g_barberAskNext = 0;

void GameBarberApplyLook(uintptr_t controller, const Appearance& look, const AppearanceMask& mask)
{
    AcquireSRWLockExclusive(&g_barberLookLock);

    // A second request for the same controller adds to the first.
    BarberAsk* ask = NULL;

    for (BarberAsk& a : g_barberAsks)
        if (a.controller == controller)
            ask = &a;

    for (int i = 0; !ask && i < BARBER_ASKS; ++i)
        if (!g_barberAsks[i].controller)
            ask = &g_barberAsks[i];

    if (!ask)
    {
        ask = &g_barberAsks[g_barberAskNext];
        g_barberAskNext = (g_barberAskNext + 1) % BARBER_ASKS;
        Log("barber tabs: a look asked for controller %016llX dropped (more than %d waiting)", (unsigned long long)ask->controller, BARBER_ASKS);
    }

    if (ask->controller != controller)
    {
        ask->look = {};
        ask->mask = {};
    }

    ask->controller = controller;

    for (int i = 0; i < DECORATION_COUNT; ++i)
        if (mask.decoration[i])
        {
            ask->look.decoration[i] = look.decoration[i];
            ask->mask.decoration[i] = true;
        }

    for (int i = 0; i < MESH_SLOT_COUNT; ++i)
        if (mask.mesh[i])
        {
            ask->look.mesh[i] = look.mesh[i];
            ask->mask.mesh[i] = true;
        }

    ReleaseSRWLockExclusive(&g_barberLookLock);
    BarberWake(controller);
}

// A controller gone: what was asked for it is not put on another made at its address.
static void ForgetBarberAsk(uintptr_t controller)
{
    AcquireSRWLockExclusive(&g_barberLookLock);

    for (BarberAsk& a : g_barberAsks)
        if (a.controller == controller)
            a.controller = 0;

    ReleaseSRWLockExclusive(&g_barberLookLock);
}

// A look the game asked for by the plugin is done once it is on: the barber
// changes these slots too, and a choice kept would undo them.
static void BarberForgetMesh(int ch, int slot)
{
    AcquireSRWLockExclusive(&g_desiredLock);
    g_mask[ch].mesh[slot] = false;
    ReleaseSRWLockExclusive(&g_desiredLock);
}

int GameBarberCharacter(uintptr_t controller)
{
    int ch = -1;
    AcquireSRWLockShared(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED && ch < 0; ++i)
        if (g_tracked[i].controller == controller)
            ch = g_tracked[i].character;

    ReleaseSRWLockShared(&g_trackedLock);
    return ch;
}

int GameBarberMesh(uintptr_t controller, int slot)
{
    Appearance look;
    return ReadLook(controller, &look) && slot >= 0 && slot < MESH_SLOT_COUNT ? look.mesh[slot] : -1;
}

int GameBarberValue(uintptr_t controller, int index)
{
    Appearance look;
    return ReadLook(controller, &look) && index >= 0 && index < DECORATION_COUNT ? look.decoration[index] : -1;
}

bool GameBarberIsPreview(uintptr_t controller)
{
    bool preview = false;
    AcquireSRWLockShared(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED; ++i)
        if (g_tracked[i].controller == controller)
            preview = g_tracked[i].preview;

    ReleaseSRWLockShared(&g_trackedLock);
    return preview;
}

bool GameBarberLook(int ch, Appearance* out, uintptr_t* controller, bool* preview)
{
    if (!ValidCharacter(ch))
        return false;

    uintptr_t best = 0;
    DWORD bestSeen = 0;
    DWORD now = GetTickCount();

    AcquireSRWLockShared(&g_trackedLock);

    // The newest one the game is still updating; preview copies are the newest.
    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        if (!g_tracked[i].controller || g_tracked[i].character != ch || now - g_tracked[i].lastSeen > BARBER_ALIVE_MS)
            continue;

        if (!best || g_tracked[i].firstSeen > bestSeen)
        {
            best = g_tracked[i].controller;
            bestSeen = g_tracked[i].firstSeen;
            *preview = g_tracked[i].preview;
        }
    }

    ReleaseSRWLockShared(&g_trackedLock);
    *controller = best;
    return best && ReadLook(best, out);
}
#endif

bool GameBarberShapesUnset(const Appearance& look)
{
    int low = 0;

    for (int i = 0; i < BARBER_FACE_ROWS + BARBER_BODY_ROWS; ++i)
        low += look.decoration[BARBER_SHAPE_ROW + i] <= 1;

    return low >= 30;
}

static const int IRIS_SIZE_ROW = 101;
static const uint8_t IRIS_SIZE_BEFORE_UPDATE = 100, IRIS_SIZE_DEFAULT = 50;

// Switching the head clears Face Details (slot 5): players lost theirs at
// every load (the face shape's head switch) and eye colour change. What it held
// before the head went away goes back for a moment once the head is back.
static const DWORD DETAILS_BACK_MS = 6000, DETAILS_AGAIN_MS = 500;

static void QueueSlot(uintptr_t controller, int slot, uint8_t from, uint8_t to);

static void KeepDetailsAway(Tracked* t, const Appearance& current)
{
    t->detailsKept = current.mesh[MESH_WHISKERS] != MESH_NONE;
    t->detailsBack = current.mesh[MESH_WHISKERS];
    t->detailsHead = current.mesh[MESH_HEAD];
    t->detailsUntil = 0;
}

static void DetailsHeadBack(Tracked* t, DWORD now)
{
    if (t->detailsKept)
    {
        t->detailsKept = false;
        t->detailsUntil = now + DETAILS_BACK_MS;
        t->detailsPutAt = 0;
    }
}

static void PutDetailsBack(uintptr_t controller, Tracked* t, const Appearance& current, DWORD now)
{
    if (!t->detailsUntil)
        return;

    if ((int)(now - t->detailsUntil) >= 0)
    {
        t->detailsUntil = 0;
        return;
    }

    if (current.mesh[MESH_HEAD] != t->detailsHead || current.mesh[MESH_WHISKERS] == t->detailsBack ||
        (t->detailsPutAt && now - t->detailsPutAt < DETAILS_AGAIN_MS))
        return;

    uintptr_t mesh;
    uint32_t count;

    if (!ReadArrayHeader(controller, 0xA0, &mesh, &count) || (uint32_t)MESH_WHISKERS >= count)
        return;

    uint8_t change[3] = { (uint8_t)MESH_WHISKERS, current.mesh[MESH_WHISKERS], t->detailsBack };
    g_queueMeshChange(controller + 0xF8, change);
    *(uint8_t*)(mesh + MESH_WHISKERS) = t->detailsBack;
    RebuildController(controller);
    t->detailsPutAt = now;
    Log("%S: face details %d back after the head switch (%s)", CHARACTER_NAMES[t->character], t->detailsBack, t->preview ? "preview" : "character");
}

static void ApplyDesired(uintptr_t controller, Tracked* t, DWORD now)
{
    int ch = t->character;
    Appearance current;

    if (!ReadLook(controller, &current))
        return;

    Appearance desired;
    AppearanceMask mask;
    GameGetDesired(ch, &desired, &mask);

    bool preview = t->preview;

#if CC_BARBER
    // The barber queued a head or body of ours: it only shows after a rebuild.
    if (InterlockedCompareExchangePointer(&g_barberChanged, NULL, (PVOID)controller) == (PVOID)controller)
    {
        Log("barber tabs: rebuilding %S after a head or body change (%s)", CHARACTER_NAMES[ch], preview ? "preview" : "character");
        RebuildController(controller);
        t->meshChangedAt = now;
        t->recolorStep = 0;
    }

    // Values and parts asked for on this copy (presets.h): the values as the
    // barber's sliders set them, the parts as its lists do, then one rebuild.
    Appearance asked;
    AppearanceMask askedMask;
    bool hasAsk = false;
    AcquireSRWLockExclusive(&g_barberLookLock);

    for (BarberAsk& a : g_barberAsks)
        if (a.controller == controller)
        {
            asked = a.look;
            askedMask = a.mask;
            a.controller = 0;
            hasAsk = true;
        }

    ReleaseSRWLockExclusive(&g_barberLookLock);

    if (hasAsk)
    {
        int rows = 0, parts = 0;

        for (int i = 0; i < DECORATION_COUNT; ++i)
            if (askedMask.decoration[i] && current.decoration[i] != asked.decoration[i])
            {
                SetDecorationValue(controller, (uint32_t)i, asked.decoration[i]);
                current.decoration[i] = asked.decoration[i];
                ++rows;
            }

        uintptr_t mesh;
        uint32_t count;
        bool meshes = ReadArrayHeader(controller, 0xA0, &mesh, &count);

        for (int i = 0; meshes && i < MESH_SLOT_COUNT && (uint32_t)i < count; ++i)
            if (askedMask.mesh[i] && current.mesh[i] != asked.mesh[i])
            {
                // As below for the chosen look: an option the list has, and
                // not Damiane's or Oongka's body taken over while loading. No
                // head, body or beard emptied: the game shows option 0 of a
                // list for an empty slot (a beard), or the one from the
                // character's file (another head than the copy's).
                if (asked.mesh[i] != MESH_NONE && asked.mesh[i] >= ReadMeshOptionCount(controller, i))
                    continue;

                if (asked.mesh[i] == MESH_NONE && (i == MESH_HEAD || i == MESH_BEARD))
                    continue;

                if (i == MESH_BODY && (asked.mesh[i] == MESH_NONE ||
                                       (current.mesh[i] == MESH_NONE && ch != CHAR_KLIFF && !preview && now - t->firstSeen < AUTO_VALUES_MS)))
                    continue;

                uint8_t change[3] = { (uint8_t)i, current.mesh[i], asked.mesh[i] };
                g_queueMeshChange(controller + 0xF8, change);
                *(uint8_t*)(mesh + i) = asked.mesh[i];
                current.mesh[i] = asked.mesh[i];
                ++parts;
            }

        if (parts)
            RebuildController(controller);

        if (rows || parts)
        {
            t->meshChangedAt = now;
            t->recolorStep = 0;
            Log("barber tabs: %S's copy given %d value(s) and %d part(s)", CHARACTER_NAMES[ch], rows, parts);
        }
    }

    if (InterlockedCompareExchangePointer(&g_barberSwapFor, NULL, (PVOID)controller) == (PVOID)controller)
    {
        uint8_t option = (uint8_t)g_barberSwapOption;
        Log("barber tabs: %S's head swapped %d -> %d for the eyes", CHARACTER_NAMES[ch], current.mesh[MESH_HEAD], option);

        // The head first, then Face Details (to the head's own and back, as for
        // the character in StartHeadReload): the game sets slot 5 against the
        // head it has, and drops it when the head changes.
        bool back = t->detailsKept && option == t->detailsHead;

        if (!back)
            KeepDetailsAway(t, current);

        QueueSlot(controller, MESH_HEAD, current.mesh[MESH_HEAD], option);
        current.mesh[MESH_HEAD] = option;

        if (back)
        {
            int plain = MenuHeadDetails(ch, t->detailsHead);

            if (plain >= 0 && plain != t->detailsBack && current.mesh[MESH_WHISKERS] == (uint8_t)plain)
            {
                QueueSlot(controller, MESH_WHISKERS, (uint8_t)plain, t->detailsBack);
                current.mesh[MESH_WHISKERS] = t->detailsBack;
            }

            DetailsHeadBack(t, now);
        }
        else
        {
            int plain = t->detailsKept ? MenuHeadDetails(ch, t->detailsHead) : -1;

            if (plain >= 0 && plain != t->detailsBack && (uint32_t)plain < ReadMeshOptionCount(controller, MESH_WHISKERS))
            {
                QueueSlot(controller, MESH_WHISKERS, current.mesh[MESH_WHISKERS], (uint8_t)plain);
                current.mesh[MESH_WHISKERS] = (uint8_t)plain;
            }
        }

        RebuildController(controller);
        t->meshChangedAt = now;
        t->recolorStep = 0;
    }

    PutDetailsBack(controller, t, current, now);

    // Slider rows from a save before them start in the middle, on every copy.
    if (HasDecorations(controller) && GameBarberShapesUnset(current))
    {
        for (int i = 0; i < BARBER_FACE_ROWS + BARBER_BODY_ROWS; ++i)
            if (current.decoration[BARBER_SHAPE_ROW + i] <= 1)
            {
                SetDecorationValue(controller, (uint32_t)(BARBER_SHAPE_ROW + i), 50);
                current.decoration[BARBER_SHAPE_ROW + i] = 50;
            }

        Log("barber tabs: %S's shape sliders set to the middle (%s)", CHARACTER_NAMES[ch], preview ? "preview" : "character");
    }

    // The later Body Shape rows: all three at 0 is a save from before them.
    if (HasDecorations(controller))
    {
        int low = 0;

        for (int i = 0; i < BARBER_BODY_MORE_ROWS; ++i)
            low += current.decoration[BARBER_BODY_MORE_ROW + i] == 0;

        for (int i = 0; low == BARBER_BODY_MORE_ROWS && i < BARBER_BODY_MORE_ROWS; ++i)
        {
            SetDecorationValue(controller, (uint32_t)(BARBER_BODY_MORE_ROW + i), 50);
            current.decoration[BARBER_BODY_MORE_ROW + i] = 50;
        }
    }

    if (HasDecorations(controller) && current.decoration[BARBER_HEIGHT_ROW] == 0)
    {
        // A save from before the row: the height stays what was last chosen.
        uint8_t row = BarberSizeRow(IdentityHeight(ch));
        SetDecorationValue(controller, BARBER_HEIGHT_ROW, row);
        current.decoration[BARBER_HEIGHT_ROW] = row;
    }

    if (HasDecorations(controller) && current.decoration[BARBER_HEAD_SIZE_ROW] == 0)
    {
        uint8_t row = BarberSizeRow(IdentityHeadSize(ch));
        SetDecorationValue(controller, BARBER_HEAD_SIZE_ROW, row);
        current.decoration[BARBER_HEAD_SIZE_ROW] = row;
    }

    // The barber's copy shows the barber's choices alone, except that it starts
    // from the look in the save: built as another gender or race, parts of that
    // look do not fit (a beard on a woman). Those come from the character, who
    // has been fitted already.
    if (preview)
    {
        memset(&mask, 0, sizeof(mask));
        Appearance own;
        uintptr_t main = MainFor(ch);
        static const int FITTED[] = { MESH_BODY, MESH_HEAD, MESH_BEARD, MESH_WHISKERS };

        if (main && main != controller && ReadLook(main, &own))
            for (int slot : FITTED)
                if (own.mesh[slot] != MESH_NONE && current.mesh[slot] != own.mesh[slot] && !MenuOptionFits(ch, slot, current.mesh[slot]))
                {
                    mask.mesh[slot] = true;
                    desired.mesh[slot] = own.mesh[slot];
                }
    }
#endif

    LONG rebuildWanted = g_rebuildWanted[ch];

    if (!preview && rebuildWanted && now - (DWORD)rebuildWanted >= REBUILD_QUIET_MS && !GameHeadRebuilding(ch) &&
        InterlockedCompareExchange(&g_rebuildWanted[ch], 0, rebuildWanted) == rebuildWanted)
    {
        // With the values sent again: Rebuild alone did not bring Damiane's
        // new body shape, only a change of clothes did.
        if (HasDecorations(controller))
            ReapplyChosenValues(controller, ch, true);
        else
            RebuildController(controller);
    }

    // The head the game puts on while loading (the save's head slot, or the
    // list's first head when the slot is empty) comes without its face shape
    // (skeleton variation): that comes with a real head swap during play.
    // When this pass swaps the head (another head than shown is chosen), it
    // brings the shape; otherwise the head is rebuilt through another one
    // once per load.
    uint8_t shownHead = current.mesh[MESH_HEAD] == MESH_NONE ? 0 : current.mesh[MESH_HEAD];
    bool otherHead = mask.mesh[MESH_HEAD] && desired.mesh[MESH_HEAD] != MESH_NONE && desired.mesh[MESH_HEAD] != shownHead;

    if (!preview && otherHead)
        t->shapeDone = true;

    // disable.txt "faceshape": no head swap for the face shape at all (a
    // player's game crashed in it for Damiane and Oongka).
    if (PartDisabled("faceshape"))
        t->shapeDone = true;

    // An empty head slot: the head comes from the character's own file, with
    // no face shape to bring (see StartHeadReload).
    if (!preview && !otherHead && current.mesh[MESH_HEAD] == MESH_NONE)
        t->shapeDone = true;

    // Not while the game is still loading and the look is being applied: a
    // head swap right after the other mesh changes froze the loading screen.
    if (!preview && !otherHead && !t->shapeDone)
        t->shapePending = true;

    if (t->shapePending && t->recolorStep < 0 && now - t->meshChangedAt >= SHAPE_AFTER_MS &&
        now - t->firstSeen >= SHAPE_SETTLE_MS && !GameHeadRebuilding(ch) && !PreviewNear(now, PREVIEW_BUILD_MS, PREVIEW_SHOWN_MS))
    {
        t->shapePending = false;
        t->shapeDone = true;
        Log("%S: head from the load, without its face shape - rebuilding it", CHARACTER_NAMES[ch]);
        // No second round: the head is mid-swap for as short a time as
        // possible (opening the inventory during a second round froze the game).
        GameReloadHead(ch, HEAD_AWAY_MS, -1, false);
    }

    // A preview copy (barber, shop) has no head rebuild: both swaps are
    // queued at once, to the next head and back.
    uint32_t headOptions = preview ? ReadMeshOptionCount(controller, MESH_HEAD) : 0;

    // Only for an empty slot: queued the same way from a head the copy already
    // showed, the swap back did not take and the copy kept the next head.
    if (preview && current.mesh[MESH_HEAD] == MESH_NONE && !otherHead && !t->shapeDone && headOptions > 1)
    {
        t->shapeDone = true;
        uint8_t other = (uint8_t)((uint32_t)shownHead + 1 < headOptions ? shownHead + 1 : shownHead - 1);
        uint8_t away[3] = { (uint8_t)MESH_HEAD, shownHead, other };
        uint8_t back[3] = { (uint8_t)MESH_HEAD, other, shownHead };
        g_queueMeshChange(controller + 0xF8, away);
        g_queueMeshChange(controller + 0xF8, back);

        uintptr_t mesh;
        uint32_t count;

        if (ReadArrayHeader(controller, 0xA0, &mesh, &count) && (uint32_t)MESH_HEAD < count)
            *(uint8_t*)(mesh + MESH_HEAD) = shownHead;

        RebuildController(controller);

        // The head comes back without its skin colour: pushed again as after
        // any mesh change.
        t->meshChangedAt = now;
        t->recolorStep = 0;
        Log("preview: %S's head swapped away and back for its face shape", CHARACTER_NAMES[ch]);
        return;
    }

    int decorationChanges = 0, meshChanges = 0;
    bool decorations = HasDecorations(controller);

    // The 2026-10-30 update made this row the iris's real size, its default 50.
    // The old 100 (the characters' files had it, and so did the plugin's start
    // values, which Reset All and created values write) gives black eyes. Looked
    // at once per controller, in a profile and in a save.
    if (decorations && !t->irisSizeChecked)
    {
        t->irisSizeChecked = true;

        if (mask.decoration[IRIS_SIZE_ROW] && desired.decoration[IRIS_SIZE_ROW] == IRIS_SIZE_BEFORE_UPDATE)
        {
            GameSetDecoration(ch, IRIS_SIZE_ROW, IRIS_SIZE_DEFAULT);
            desired.decoration[IRIS_SIZE_ROW] = IRIS_SIZE_DEFAULT;
            Log("%S: iris size %d in the profile (black eyes) - set to %d", CHARACTER_NAMES[ch], IRIS_SIZE_BEFORE_UPDATE, IRIS_SIZE_DEFAULT);
        }
        else if (!mask.decoration[IRIS_SIZE_ROW] && current.decoration[IRIS_SIZE_ROW] == IRIS_SIZE_BEFORE_UPDATE)
        {
            SetDecorationValue(controller, IRIS_SIZE_ROW, IRIS_SIZE_DEFAULT);
            current.decoration[IRIS_SIZE_ROW] = IRIS_SIZE_DEFAULT;
            ++decorationChanges;
            Log("%S: iris size %d in the save (black eyes) - set to %d", CHARACTER_NAMES[ch], IRIS_SIZE_BEFORE_UPDATE, IRIS_SIZE_DEFAULT);
        }
    }

    for (int i = 0; decorations && i < DECORATION_COUNT; ++i)
    {
        if (!mask.decoration[i] || current.decoration[i] == desired.decoration[i])
            continue;

        SetDecorationValue(controller, (uint32_t)i, desired.decoration[i]);
        ++decorationChanges;
    }

    // The body last: swapped before the head in the same pass, its shape did
    // not fit the new head's neck (a gap until the body was changed again).
    for (int step = 0; step < MESH_SLOT_COUNT; ++step)
    {
        int slot = (step + 1) % MESH_SLOT_COUNT;

        if (!mask.mesh[slot])
            continue;

        if (current.mesh[slot] == desired.mesh[slot])
        {
#if CC_BARBER
            BarberForgetMesh(ch, slot);
#endif
            continue;
        }

        // Damiane's and Oongka's body comes from their appearance file. Taken
        // over by the list while the game was still loading, the game crashed
        // (players with Body Shape values saved for the character they load as).
        if (slot == MESH_BODY && current.mesh[slot] == MESH_NONE && ch != CHAR_KLIFF && !preview &&
            now - t->firstSeen < AUTO_VALUES_MS)
            continue;

        // MESH_NONE removes the part (the barber accepts it without a range check).
        uint32_t options = ReadMeshOptionCount(controller, slot);

        if (desired.mesh[slot] != MESH_NONE && desired.mesh[slot] >= options)
            continue;

        // Logged before the change, so a crash in it names the slot.
        Log("  %S mesh %d: %d -> %d", CHARACTER_NAMES[ch], slot, current.mesh[slot], desired.mesh[slot]);
        // An empty slot that has options shows its option 0 (a woman's empty
        // beard slot shows a beard); the swap has to name that part to remove it.
        uint8_t shown = current.mesh[slot] == MESH_NONE && options ? 0 : current.mesh[slot];
        uint8_t change[3] = { (uint8_t)slot, shown, desired.mesh[slot] };
        g_queueMeshChange(controller + 0xF8, change);
#if CC_BARBER
        BarberForgetMesh(ch, slot);
#endif

        // A preview copy (shop, barber) starts from a default look and may add
        // that look's beard after this swap, while it builds itself; the beard
        // it started with is swapped out again a little later (see
        // RequeueBeard). Its base look's beard (option 0) is named too.
        if (slot == MESH_BEARD && preview)
        {
            if (!t->beardNoted)
            {
                t->firstBeard = shown;
                t->beardNoted = true;
            }

            if (shown != 0 && options)
            {
                uint8_t baseBeard[3] = { (uint8_t)slot, 0, desired.mesh[slot] };
                g_queueMeshChange(controller + 0xF8, baseBeard);
            }
        }

        uintptr_t mesh;
        uint32_t count;

        if (ReadArrayHeader(controller, 0xA0, &mesh, &count) && (uint32_t)slot < count)
            *(uint8_t*)(mesh + slot) = desired.mesh[slot];

        ++meshChanges;
    }

    if (!decorationChanges && !meshChanges)
        return;

    RebuildController(controller);

    if (meshChanges)
    {
        t->meshChangedAt = now;
        t->recolorStep = 0;
    }

    Log("applied %d appearance values and %d meshes to %S", decorationChanges, meshChanges, CHARACTER_NAMES[ch]);

    // Research: every mesh slot and how many options it has.
    if (meshChanges && RESEARCH_LOG)
    {
        char line[256];
        int len = sprintf_s(line, "  meshes now:");

        for (int s = 0; s < MESH_SLOT_COUNT; ++s)
            len += sprintf_s(line + len, sizeof(line) - len, " %d/%u", current.mesh[s] == desired.mesh[s] || !mask.mesh[s]
                ? current.mesh[s] : desired.mesh[s], ReadMeshOptionCount(controller, s));

        Log("%s", line);
    }

    // The game may clamp a value (for example a colour beyond the palette).
    // Accept what it settled on, otherwise it would be re-applied forever -
    // judged on the character's own controller, never on a preview.
    if (preview || controller != MainFor(ch))
        return;

    Appearance result;

    if (!ReadLook(controller, &result))
        return;

    AcquireSRWLockExclusive(&g_desiredLock);

    for (int i = 0; decorations && i < DECORATION_COUNT; ++i)
    {
        if (g_mask[ch].decoration[i] && g_desired[ch].decoration[i] == desired.decoration[i] &&
            result.decoration[i] != desired.decoration[i])
        {
            Log("  value %d: game kept %d instead of %d", i, result.decoration[i], desired.decoration[i]);
            g_desired[ch].decoration[i] = result.decoration[i];
        }
    }

    for (int slot = 0; slot < MESH_SLOT_COUNT; ++slot)
    {
        if (g_mask[ch].mesh[slot] && g_desired[ch].mesh[slot] == desired.mesh[slot] &&
            result.mesh[slot] != desired.mesh[slot])
        {
            Log("  mesh %d: game kept %d instead of %d", slot, result.mesh[slot], desired.mesh[slot]);
            g_desired[ch].mesh[slot] = result.mesh[slot];
        }
    }

    ReleaseSRWLockExclusive(&g_desiredLock);
}

// ---------------------------------------------------------------------------
// Head rebuild: the game reads the eye files again when the head is rebuilt
// ---------------------------------------------------------------------------
//
// Found by testing:
//  - re-queueing the same head, or going away and back at once, reuses the
//    loaded head (old eyes);
//  - the other head has to stay about a second, otherwise coming back also
//    reuses the old head;
//  - the head comes back without its skin colour, and re-sending the same
//    value does not fix it: the value is moved one step and back;
//  - a rebuild right after another (colours picked quickly) can come back to
//    eyes the game still holds: it is done again, away for longer, when the
//    eyes were not read on the way back.

enum HeadPhase { HEAD_IDLE, HEAD_AWAY, HEAD_BACK, HEAD_NUDGED };

static const int SKIN_COLOR = 22;
static const DWORD SKIN_NUDGE_AFTER_MS = 1200;
static const DWORD SKIN_RESTORE_AFTER_MS = 100;
static const int RETRY_AWAY_MS = 2500;
// A step not taken this long (its character gone, a load meanwhile): the
// rebuild is given up, or every other character's would wait for it.
static const DWORD HEAD_STUCK_MS = 10000;

static volatile LONG g_headRequested[CHARACTER_COUNT] = {};
static volatile LONG g_headAwayMs[CHARACTER_COUNT] = { HEAD_AWAY_MS, HEAD_AWAY_MS, HEAD_AWAY_MS };
static volatile LONG g_headAwayOption[CHARACTER_COUNT] = { -1, -1, -1 };   // -1 = a neighbouring head
static HeadPhase g_headPhase = HEAD_IDLE;
static int g_headCharacter = -1;
static uintptr_t g_headController = 0;  // the controller the rebuild was started on
static uint8_t g_headReturn = 0, g_headAway = 0, g_skin = 0;
static uint8_t g_detailsReturn = MESH_NONE, g_detailsAway = MESH_NONE;
static DWORD g_headAt = 0;
static LONG g_eyeReadsAtBack = 0;
static volatile LONG g_headRetried[CHARACTER_COUNT] = {};

void GameReloadHead(int ch, int awayMs, int awayOption, bool retry)
{
    if (!ValidCharacter(ch))
        return;

    InterlockedExchange(&g_headAwayMs[ch], awayMs);
    InterlockedExchange(&g_headAwayOption[ch], awayOption);
    InterlockedExchange(&g_headRetried[ch], retry ? 0 : 1);
    InterlockedExchange(&g_headRequested[ch], 1);
}

static HeadChooser g_headChooser = NULL;

void GameSetHeadChooser(HeadChooser chooser)
{
    g_headChooser = chooser;
}

bool GameHeadRebuilding(int ch)
{
    return ValidCharacter(ch) && (g_headRequested[ch] || (g_headPhase != HEAD_IDLE && g_headCharacter == ch));
}

// A slot's change queued, as the game's lists do (shown at the next rebuild).
static void QueueSlot(uintptr_t controller, int slot, uint8_t from, uint8_t to)
{
    uint8_t change[3] = { (uint8_t)slot, from, to };
    g_queueMeshChange(controller + 0xF8, change);

    uintptr_t mesh;
    uint32_t count;

    if (ReadArrayHeader(controller, 0xA0, &mesh, &count) && (uint32_t)slot < count)
        *(uint8_t*)(mesh + slot) = to;
}

static void SwitchHead(uintptr_t controller, uint8_t from, uint8_t to)
{
    QueueSlot(controller, MESH_HEAD, from, to);
    RebuildController(controller);
}

// Starts the rebuild. Returns false if the head cannot be switched.
static bool StartHeadReload(uintptr_t controller, Tracked* t, int ch, DWORD now)
{
    Appearance current;

    if (!ReadLook(controller, &current))
        return false;

    uint8_t head = current.mesh[MESH_HEAD];
    uint32_t options = ReadMeshOptionCount(controller, MESH_HEAD);

    // An empty slot: the head is the one the character's own file gives (as
    // Damiane's and Oongka's body), none of the list's, with no face shape or
    // eye copy of its own. Switched in from the list, Damiane's game hung in
    // the rebuild (a player, 2026-11-03), and Oongka kept the list's first head.
    if (head == MESH_NONE)
    {
        Log("head rebuild (%S): no head in the slot (the one from their file) - not switched", CHARACTER_NAMES[ch]);
        return false;
    }

    if (options < 2)
        return false;

    LONG away = g_headAwayOption[ch];

    if (away < 0 && g_headChooser)
        away = g_headChooser(ch, head);

    if (away < 0 || away == head || (uint32_t)away >= options)
        away = head + 1 < (int)options ? head + 1 : head - 1;

    // Face Details (slot 5, another head mixed into this one) show their shape,
    // as the head does, only once slot 5 is changed in play: loaded from a save
    // they were there but not seen. With the head, slot 5 goes to the head's
    // own details and back.
    uint8_t details = current.mesh[MESH_WHISKERS];
    int plain = details != MESH_NONE ? MenuHeadDetails(ch, head) : -1;
    bool detailsAway = plain >= 0 && plain != details && (uint32_t)plain < ReadMeshOptionCount(controller, MESH_WHISKERS);
    g_detailsReturn = details;
    g_detailsAway = detailsAway ? (uint8_t)plain : MESH_NONE;

    KeepDetailsAway(t, current);
    QueueSlot(controller, MESH_HEAD, head, (uint8_t)away);

    if (detailsAway)
        QueueSlot(controller, MESH_WHISKERS, details, g_detailsAway);

    RebuildController(controller);
    g_headCharacter = ch;
    g_headController = controller;
    g_headReturn = head;
    g_headAway = (uint8_t)away;
    g_skin = current.decoration[SKIN_COLOR];
    g_headAt = now;
    g_headPhase = HEAD_AWAY;
    Log("head rebuild (%S): head %d -> %d%s", CHARACTER_NAMES[ch], head, (int)away, detailsAway ? " (face details with it)" : "");
    return true;
}

// Once per request, unless another one is already waiting.
static void RetryIfEyesKept(int ch)
{
    if (EyesReadCount(ch) != g_eyeReadsAtBack || g_headRequested[ch] || InterlockedExchange(&g_headRetried[ch], 1))
        return;

    Log("head rebuild (%S): the eyes were not read again - once more, away for longer", CHARACTER_NAMES[ch]);
    InterlockedExchange(&g_headAwayMs[ch], RETRY_AWAY_MS);
    InterlockedExchange(&g_headAwayOption[ch], -1);     // chosen again: a spare may hold another head now
    InterlockedExchange(&g_headRequested[ch], 1);
}

// Returns true while this character's rebuild is in progress (its look must
// not be enforced in between).
static bool StepHeadReload(uintptr_t controller, Tracked* t, DWORD now)
{
    int ch = t->character;

    if (g_headPhase != HEAD_IDLE && now - g_headAt > HEAD_STUCK_MS)
    {
        Log("head rebuild (%S): no step for %lu s (the character gone meanwhile?) - given up", CHARACTER_NAMES[g_headCharacter],
            (unsigned long)(HEAD_STUCK_MS / 1000));
        g_headPhase = HEAD_IDLE;
        g_headCharacter = -1;
        g_headController = 0;
    }

    if (g_headPhase == HEAD_IDLE)
    {
        // A character in the world waits while a preview copy is being built.
        if (!t->preview && g_headRequested[ch] && PreviewNear(now, PREVIEW_BUILD_MS, 0))
            return false;

        if (!InterlockedExchange(&g_headRequested[ch], 0))
            return false;

        return StartHeadReload(controller, t, ch, now);
    }

    // Another character's rebuild is running, or this character's on another
    // controller (one from before a load): this one waits.
    if (ch != g_headCharacter || controller != g_headController)
        return false;

    switch (g_headPhase)
    {
    case HEAD_AWAY:
        if (now - g_headAt < (DWORD)g_headAwayMs[ch])
            return true;

        g_eyeReadsAtBack = EyesReadCount(ch);

        // The head first, then Face Details: the game sets slot 5 against the
        // head it has, and drops it when the head changes.
        QueueSlot(controller, MESH_HEAD, g_headAway, g_headReturn);

        if (g_detailsAway != MESH_NONE)
            QueueSlot(controller, MESH_WHISKERS, g_detailsAway, g_detailsReturn);

        RebuildController(controller);
        DetailsHeadBack(t, now);
        g_headAt = now;
        g_headPhase = HEAD_BACK;
        t->meshChangedAt = now;
        t->recolorStep = 0;
        Log("head rebuild (%S): back to head %d", CHARACTER_NAMES[ch], g_headReturn);
        return true;

    case HEAD_BACK:
        if (now - g_headAt < SKIN_NUDGE_AFTER_MS)
            return true;

        if (!HasDecorations(controller))
        {
            g_headPhase = HEAD_IDLE;
            g_headCharacter = -1;
            g_headController = 0;
            Log("head rebuild (%S): done", CHARACTER_NAMES[ch]);
            RetryIfEyesKept(ch);
            return false;
        }

        SetDecorationValue(controller, SKIN_COLOR, (uint8_t)(g_skin > 0 ? g_skin - 1 : g_skin + 1));
        RebuildController(controller);
        g_headAt = now;
        g_headPhase = HEAD_NUDGED;
        return true;

    case HEAD_NUDGED:
        if (now - g_headAt < SKIN_RESTORE_AFTER_MS)
            return true;

        SetDecorationValue(controller, SKIN_COLOR, g_skin);
        RebuildController(controller);
        g_headPhase = HEAD_IDLE;
        g_headCharacter = -1;
        g_headController = 0;
        Log("head rebuild (%S): done (skin colour %d restored)", CHARACTER_NAMES[ch], g_skin);
        RetryIfEyesKept(ch);
        return false;

    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// Controller updates
// ---------------------------------------------------------------------------

// Diagnostics: every controller with a full mesh list, the first time it is
// seen (a few dozen at most), with its marker count.
static void LogCandidate(uintptr_t controller)
{
    static const int MAX_LOGGED = 30;
    static uintptr_t logged[MAX_LOGGED];
    static int count = 0;

    uintptr_t mesh;
    uint32_t slots;
    uint8_t look[4] = { 0xFF, 0xFF, 0xFF, 0xFF };

    if (count >= MAX_LOGGED || !ReadArrayHeader(controller, 0xA0, &mesh, &slots) || slots != MESH_SLOT_COUNT)
        return;

    for (int i = 0; i < count; ++i)
        if (logged[i] == controller)
            return;

    logged[count++] = controller;
    SafeRead(mesh, look, sizeof(look));
    uint32_t marker = 0;
    int ch = CharacterOf(controller, &marker);
    uint32_t kind = 0;
    SafeRead(controller + 0x1C, &kind, sizeof(kind));
    Log("controller %016llX: marker options %u (%S), body %d head %d hair %d, player-like %d, kind %u",
        (unsigned long long)controller, marker, ch >= 0 ? CHARACTER_NAMES[ch] : L"unknown",
        look[0], look[1], look[2], IsPlayerLike(controller) ? 1 : 0, kind);
}

static void OnControllerUpdate(uintptr_t controller)
{
    DWORD now = GetTickCount();
    RetryKeptRebuild(controller);

    if (now - g_seenCleared > 5000)
    {
        memset(g_seen, 0, sizeof(g_seen));
        g_seenCleared = now;
    }

    size_t h = (controller >> 6) % SEEN_SIZE;

    if (g_seen[h] != controller)
    {
        g_seen[h] = controller;
        bool playerLike = IsPlayerLike(controller);
#if CC_RESEARCH
        if (playerLike)
            g_researchPlayerLike = controller;
        else
        {
            uintptr_t mesh;
            uint32_t slots;
            uint8_t body = 0;
            uint64_t vtable = 0;

            if (SafeRead(controller, &vtable, sizeof(vtable)) && vtable == g_controllerVtable &&
                ReadArrayHeader(controller, 0xA0, &mesh, &slots) && slots == MESH_SLOT_COUNT && SafeRead(mesh, &body, 1) && body == 0xFF)
                g_researchNoBody = controller;
        }
#endif
        g_seenPlayer[h] = playerLike && Track(controller, now) ? 1 : 0;
        LogCandidate(controller);
    }

    if (!g_seenPlayer[h])
        return;

    AcquireSRWLockShared(&g_trackedLock);
    Tracked* t = NULL;

    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        if (g_tracked[i].controller == controller)
            t = &g_tracked[i];
    }

    ReleaseSRWLockShared(&g_trackedLock);

    // Another controller at a tracked one's address: found anew at its next update.
    if (t && AddressReused(controller, t))
    {
        Log("%S: controller %016llX is another one now (made at a freed one's address)", CHARACTER_NAMES[t->character],
            (unsigned long long)controller);
        Untrack(controller);
        g_seen[h] = 0;
        return;
    }

    // Seen even when another thread is applying, so a character updated at
    // the same moment as another still counts as present.
    if (t)
    {
        t->lastSeen = now;
        InterlockedIncrement(&t->updates);
    }

    // Only one thread applies at a time.
    if (InterlockedCompareExchange(&g_applying, 1, 0) != 0)
    {
        if (t)
            InterlockedIncrement(&t->busy);
        return;
    }

    // Preview copies (a shop's fitting, the barber's) get the chosen look too,
    // after the same settling time: otherwise a shop shows the look the game
    // has on record (for a woman Kliff, a male body). Changing them at once
    // crashed the barber, before the settling time existed. disable.txt
    // "previews" leaves them alone.
    if (t && RESEARCH_LOG)
        WatchBuild(controller, t, now);

    bool preview = t && t->preview;

    if (preview && PartDisabled("previews"))
        t = NULL;

    // A character is being built for a while after they appear; the game
    // gives them their appearance values once done. Changing meshes before
    // that crashed the game. Characters it never gives values to (Oongka) are
    // left alone until they have been around a while.
    // Preview copies wait much less. The game sets them up about 0.1 s after
    // they appear (owner at +0x10) and processes their build list by about
    // 0.3 s; the barber's copy has its values from the start, and changing its
    // meshes at once (19 ms) crashed the game.
    DWORD settle = !HasDecorations(controller) ? SETTLE_MS : preview ? PREVIEW_SETTLE_MS : SETTLE_MIN_MS;
    uintptr_t owner = 0;

    // Counted in the game's own updates of the copy as well, so a slower PC
    // (fewer updates per second) waits longer: 0.15 s was about 20 updates.
    if (t && (now - t->firstSeen < settle ||
        (preview && (t->updates < PREVIEW_SETTLE_UPDATES || !SafeRead(controller + 0x10, &owner, sizeof(owner)) || !owner))))
        t = NULL;

    // Nothing of the look while a world loads (see WorldRunning): it is applied
    // once the game's clock runs.
    if (t && !WorldRunning(now))
        t = NULL;

    // A copy's look also waits a while after each Rebuild the game does of it:
    // 28 ms after the barber's first one, the values written into Damiane's new
    // copy (her save had none of the plugin's rows yet) crashed a player's game.
    DWORD rebuiltAt = t && preview ? GameRebuiltAt(controller) : 0;
    bool copyBuilding = rebuiltAt && now - rebuiltAt < PREVIEW_AFTER_BUILD_MS;

    // Settled without appearance values: create them once (not for preview
    // copies; disable.txt "values" leaves it to the barber). The look is
    // applied at the next check, not in the same frame as the rebuild.
    bool wanted = t && (g_valuesWanted[t->character] ||
        (now - t->firstSeen >= AUTO_VALUES_MS && HasSavedLook(t->character)));

    if (t && !preview && wanted && !HasDecorations(controller) && !t->valuesTried &&
        !PartDisabled("values"))
    {
        t->valuesTried = true;

        if (!g_valuesWanted[t->character])
            Log("%S: no appearance values after %lu s - creating them for the saved look", CHARACTER_NAMES[t->character],
                AUTO_VALUES_MS / 1000);

        if (CreateValues(controller, t->character))
        {
            // Used up: after another load it takes the editor again.
            InterlockedExchange(&g_valuesWanted[t->character], 0);
            Log("%S: rebuilding with the new appearance values", CHARACTER_NAMES[t->character]);
            RebuildController(controller);
            Log("%S: rebuilt", CHARACTER_NAMES[t->character]);
            t->valuesCreatedAt = now;
            t = NULL;
        }
    }

    // Values just created: the character is rebuilt first, the look follows.
    if (t && t->valuesCreatedAt && now - t->valuesCreatedAt < VALUES_SETTLE_MS)
        t = NULL;

    // Without appearance values the look is not applied: changing the meshes
    // of such a character (while a save loads) crashed the game. They get
    // values from the editor (F6-F8) or a barber visit. Preview copies get
    // the meshes all the same (the colours need values): a memory scene's
    // Kliff is such a copy, and as a woman he kept the list's first head, a
    // man's, on her body.
    if (t && !HasDecorations(controller) && !preview)
    {
        if (!t->noValuesNoted)
        {
            t->noValuesNoted = true;
            Log("%S has no appearance values yet - the look is applied once the editor is opened for them (or after a barber visit)",
                CHARACTER_NAMES[t->character]);
        }

        t = NULL;
    }

    // A head rebuild is for the character's own controller.
    if (t && !preview && StepHeadReload(controller, t, now))
        t = NULL;

    if (t)
    {
        UnderwearUpdate(controller, t->character, t->preview);
        ArmorUpdate(controller, t->character, t->preview);
#if CC_BARBER
        BarberArmorUpdate(controller, t->preview);
#endif
        HeelsUpdate(controller, t->character, t->preview, now);
        LONG version = g_desiredVersion[t->character];

        // Apply at once after a change, and re-check once a second so a look
        // the game restored from the save is corrected again.
        if (!copyBuilding && (t->appliedVersion != version || now - t->lastCheck >= CHECK_INTERVAL_MS))
        {
            t->lastCheck = now;
            t->appliedVersion = version;
            InterlockedIncrement(&t->applied);

            if (IsPlayerLike(controller))
                ApplyDesired(controller, t, now);
            else
                Untrack(controller);
        }
        else if (!copyBuilding && t->recolorStep >= 0 && now - t->meshChangedAt >= RECOLOR_DELAYS_MS[t->recolorStep])
        {
            RequeueBeard(controller, t);
            ReapplyChosenValues(controller, t->character, t->recolorStep >= REBUILD_STEP);

            if (++t->recolorStep >= RECOLOR_STEPS)
                t->recolorStep = -1;
        }
    }

    InterlockedExchange(&g_applying, 0);
}

// ---------------------------------------------------------------------------
// The look, fitted before the game builds a character. The game builds a
// character's look from the controller's lists in three steps, the first one
// "BuildLook" (rva 831A90 on build 6AF5D198): when a save loads (after the
// save's lists are copied in), at the barber's Rebuild, and for a part change.
// The plugin used to put its own changes in afterwards and rebuild - seconds
// after the character showed: Damiane stood there with a beard after every load
// (her beard slot's "none" falls back to option 0), a woman Kliff with the man's
// head. Here the same changes (MenuFitBeforeBuild) go in just before the game
// builds: nothing shows wrong, and nothing is rebuilt. BuildLook works through
// the controller's queue of mesh changes (+0xF8: 3 bytes each - slot, option
// before, option after; their number at +0x100), so a change goes into the
// queue's entry for the slot (its "after"), or is queued with the game's own
// function when the slot has none, and into the list as well - as the plugin's
// later way does (queue, list, Rebuild). What FitCharacter and the look's own
// way do afterwards stays, as the net. disable.txt "prebuild" leaves it out.
// ---------------------------------------------------------------------------

typedef void* (__fastcall* BuildLookFn)(uintptr_t controller, void* a, void* b, void* c);
static BuildLookFn g_originalBuildLook = NULL;
static const unsigned char BUILD_LOOK_START[] = { 0x48, 0x85, 0xD2, 0x0F, 0x84 };
static volatile LONG g_fitLogged = 0;

static bool WriteByte(uintptr_t at, uint8_t value)
{
    __try
    {
        *(uint8_t*)at = value;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static void FitBeforeBuild(uintptr_t controller)
{
    uintptr_t mesh = 0;
    uint32_t count = 0, marker = 0;
    Appearance look;

    // A hero's controller with a look from a save (lists and values).
    if (!IsPlayerLike(controller) || !HasDecorations(controller) || !ReadArrayHeader(controller, 0xA0, &mesh, &count) ||
        count != MESH_SLOT_COUNT || !ReadLook(controller, &look))
        return;

    int ch = CharacterOf(controller, &marker);

    if (ch < 0)
        return;

    uint32_t counts[MESH_SLOT_COUNT];
    Appearance before = look;

    for (int i = 0; i < MESH_SLOT_COUNT; ++i)
        counts[i] = ReadMeshOptionCount(controller, i);

    unsigned changed = MenuFitBeforeBuild(ch, &look, counts);

    if (!changed)
        return;

    // The queue as the game is about to work through it.
    static const uint32_t QUEUE_MAX = 64;
    uintptr_t queue = 0;
    uint32_t queued = 0;
    uint8_t entries[QUEUE_MAX * 3] = {};

    if (!SafeRead(controller + 0xF8, &queue, sizeof(queue)) || !SafeRead(controller + 0x100, &queued, sizeof(queued)) || queued > QUEUE_MAX ||
        (queued && (!queue || !SafeRead(queue, entries, queued * 3))))
        return;

    char text[200] = "";
    size_t length = 0;

    for (int i = 0; i < MESH_SLOT_COUNT; ++i)
    {
        if (!(changed & (1u << i)))
            continue;

        // The slot's last entry gets the new option as its "after"; a slot without one is queued.
        int at = -1;

        for (uint32_t k = 0; k < queued; ++k)
            if (entries[k * 3] == i)
                at = (int)k;

        const char* how = "queued";

        if (at >= 0)
        {
            if (!WriteByte(queue + (size_t)at * 3 + 2, look.mesh[i]))
                continue;

            how = "in the queue";
        }
        else
        {
            uint8_t change[3] = { (uint8_t)i, before.mesh[i], look.mesh[i] };
            g_queueMeshChange(controller + 0xF8, change);
        }

        WriteByte(mesh + i, look.mesh[i]);

        if (length + 40 < sizeof(text))
            length += sprintf_s(text + length, sizeof(text) - length, "%smesh %d: %d -> %d (%s)", length ? ", " : "", i, before.mesh[i],
                                look.mesh[i], how);
    }

    if (InterlockedIncrement(&g_fitLogged) <= 40)
    {
        char was[QUEUE_MAX * 12 + 1] = "";
        size_t n = 0;

        for (uint32_t k = 0; k < queued && n + 14 < sizeof(was); ++k)
            n += sprintf_s(was + n, sizeof(was) - n, "%s%d:%d>%d", k ? " " : "", entries[k * 3], entries[k * 3 + 1], entries[k * 3 + 2]);

        Log("%S fitted before the game builds them (controller %016llX): %s; the game's queue was [%s]", CHARACTER_NAMES[ch],
            (unsigned long long)controller, text, was);
    }
}

static void* __fastcall HookedBuildLook(uintptr_t controller, void* a, void* b, void* c)
{
    FitBeforeBuild(controller);
    return g_originalBuildLook(controller, a, b, c);
}

static void HookBuildLook()
{
    void* target = (void*)AddressOf(ADDR_BUILDLOOK);

    if (PartDisabled("prebuild"))
    {
        Log("prebuild: switched off (disable.txt) - the look is fitted after the game builds a character");
        return;
    }

    // On the known build the start is checked (another plugin's hook on it is fine).
    if (!target || (AddressesKnownBuild() && !CodeUsable(target, BUILD_LOOK_START, sizeof(BUILD_LOOK_START), "prebuild (the look's build)")) ||
        MH_CreateHook(target, (void*)&HookedBuildLook, (void**)&g_originalBuildLook) != MH_OK || MH_EnableHook(target) != MH_OK)
    {
        g_originalBuildLook = NULL;
        Log("prebuild: the game's build of a look was not found - the look is fitted after the game builds a character");
        return;
    }

    Log("prebuild: the look is fitted before the game builds a character");
}

static uint64_t __fastcall HookedSlot(uint64_t self, uint64_t a, uint64_t b, uint64_t c)
{
    OnControllerUpdate((uintptr_t)self);
    return g_originalSlot(self, a, b, c);
}

void GameLogCharacter(int ch)
{
    DWORD now = GetTickCount();
    uintptr_t main = MainFor(ch);
    int found = 0;

    AcquireSRWLockShared(&g_trackedLock);

    for (int i = 0; i < MAX_TRACKED; ++i)
    {
        const Tracked& t = g_tracked[i];

        if (!t.controller || t.character != ch)
            continue;

        ++found;
        Log("  %S controller %016llX%s: seen %lu ms ago, %ld updates (%ld while busy), checked %ld times, head rebuild %s",
            CHARACTER_NAMES[ch], (unsigned long long)t.controller, t.controller == main ? " (main)" : "",
            now - t.lastSeen, t.updates, t.busy, t.applied,
            g_headRequested[ch] ? "requested" : g_headCharacter == ch ? "running" : "idle");
    }

    ReleaseSRWLockShared(&g_trackedLock);

    if (!found)
        Log("  %S: no controller known", CHARACTER_NAMES[ch]);
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

// Checks that vtable[-1] points at RTTI naming the expected class, so a game
// update that moves things is detected instead of crashing.
static bool VerifyVtable(uintptr_t vtable, const char* rttiName)
{
    uint64_t col = 0;
    uint32_t locator[6];
    char name[128] = { 0 };

    if (!SafeRead(vtable - 8, &col, sizeof(col)) ||
        !SafeRead((uintptr_t)col, locator, sizeof(locator)) || locator[0] != 1)
        return false;

    if (!SafeRead(g_base + locator[3] + 0x10, name, sizeof(name) - 1))
        return false;

    return strcmp(name, rttiName) == 0;
}

bool GameInit()
{
    g_base = (uintptr_t)GetModuleHandleA(NULL);
    g_controllerVtable = AddressOf(ADDR_CONTROLLERVTABLE);

    if (!g_controllerVtable || !VerifyVtable(g_controllerVtable, CONTROLLER_RTTI))
    {
        Log("ERROR: this game version is not supported (controller class not found)");
        return false;
    }

    g_setDecorationRaw = (SetDecorationFn)AddressOf(ADDR_SETDECORATION);
    g_normalizeDecoration = (NormalizeDecorationFn)AddressOf(ADDR_NORMALIZEDECORATION);
    g_queueMeshChange = (QueueMeshChangeFn)AddressOf(ADDR_QUEUEMESHCHANGE);
    g_rebuildRaw = (RebuildFn)AddressOf(ADDR_REBUILD);
    FindRenderContextCheck();

    if (!g_setDecorationRaw || !g_normalizeDecoration || !g_queueMeshChange || !g_rebuildRaw)
    {
        Log("ERROR: this game version is not supported (appearance functions not found)");
        return false;
    }

    MH_STATUS init = MH_Initialize();

    if ((init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) ||
        MH_CreateHook((void*)g_rebuildRaw, (void*)&HookedRebuild, (void**)&g_originalRebuild) != MH_OK ||
        MH_EnableHook((void*)g_rebuildRaw) != MH_OK)
    {
        Log("ERROR: could not hook the rebuild");
        return false;
    }

    uint64_t* entry = (uint64_t*)(g_controllerVtable + HOOK_SLOT * 8);
    DWORD oldProtect = 0;

    if (!VirtualProtect(entry, 8, PAGE_READWRITE, &oldProtect))
    {
        Log("ERROR: could not hook the controller");
        return false;
    }

    g_originalSlot = (SlotFn)*entry;
    *entry = (uint64_t)&HookedSlot;
    VirtualProtect(entry, 8, oldProtect, &oldProtect);

    Log("game hooks installed (module base %016llX)", (unsigned long long)g_base);
    HookBuildLook();
    return true;
}

#if CC_RESEARCH
// Research (command.txt "arrays"): the character's controller fields that look
// like arrays (pointer, then a count), and objects it points at whose arrays
// have the counts of a customization (+0x30: 250 values, +0x40: 16 meshes,
// +0x50: 3072 bone values, as the game's reader fills them, rva 80EA60).
static uintptr_t ResearchController(int ch)
{
    uintptr_t controller = GameController(ch);
    if (controller)
        return controller;

    return ch == CHAR_DAMIANE && g_researchNoBody ? g_researchNoBody : g_researchPlayerLike;
}

void GameResearchArrays(int ch)
{
    uintptr_t controller = ResearchController(ch);

    if (!controller)
    {
        Log("arrays: %S not found yet (and no player-like controller seen)", CHARACTER_NAMES[ch]);
        return;
    }

    if (!GameController(ch))
        Log("arrays: %S not known (package not mounted?) - the last player-like controller instead", CHARACTER_NAMES[ch]);

    Log("arrays: %S controller %016llX", CHARACTER_NAMES[ch], (unsigned long long)controller);

    for (size_t offset = 0x08; offset <= 0x140; offset += 8)
    {
        uint64_t field[2];
        uint8_t first[16] = {};

        if (!SafeRead(controller + offset, field, sizeof(field)) || field[0] < 0x10000)
            continue;

        uint32_t count = (uint32_t)(field[1] & 0xFFFFFFFF);
        uint64_t counts[3];

        if (count > 0 && count <= 100000 && SafeRead((uintptr_t)field[0], first, sizeof(first)))
            Log("  +0x%03zX: %u entries at %016llX: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X",
                offset, count, (unsigned long long)field[0], first[0], first[1], first[2], first[3], first[4], first[5],
                first[6], first[7], first[8], first[9], first[10], first[11], first[12], first[13], first[14], first[15]);

        // A customization object: its decoration, mesh and bone array counts.
        uintptr_t object = (uintptr_t)field[0];

        if (SafeRead(object + 0x30, &counts[0], 8) && SafeRead(object + 0x40, &counts[1], 8) &&
            SafeRead(object + 0x50, &counts[2], 8) && (uint32_t)counts[0] == DECORATION_COUNT && (uint32_t)counts[1] == 16)
            Log("  +0x%03zX points at a customization: values %u, meshes %u, bone values %u", offset,
                (uint32_t)counts[0], (uint32_t)counts[1], (uint32_t)counts[2]);
    }
}

// Research (command.txt "bone"): writes one entry (width 1 or 2 bytes) of the
// controller's array at offset - or, with object set, of the customization
// object the controller points at there (its bone values at +0x48) - and
// rebuilds the character when asked.
void GameResearchBone(int ch, size_t offset, bool object, uint32_t slot, uint32_t value, int width, bool rebuild)
{
    uintptr_t controller = ResearchController(ch);
    uint64_t field[2];

    if (!controller || !SafeRead(controller + offset, field, sizeof(field)) || field[0] < 0x10000)
    {
        Log("bone: no array at +0x%zX", offset);
        return;
    }

    if (object && (!SafeRead((uintptr_t)field[0] + 0x48, field, sizeof(field)) || field[0] < 0x10000))
    {
        Log("bone: no bone values in the object at +0x%zX", offset);
        return;
    }

    uint32_t count = (uint32_t)(field[1] & 0xFFFFFFFF);

    if (slot >= count || (width != 1 && width != 2))
    {
        Log("bone: slot %u out of %u (width %d)", slot, count, width);
        return;
    }

    uint8_t* at = (uint8_t*)field[0] + (size_t)slot * width;
    uint32_t before = width == 2 ? *(uint16_t*)at : *at;

    __try
    {
        if (width == 2)
            *(uint16_t*)at = (uint16_t)value;
        else
            *at = (uint8_t)value;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("bone: could not write slot %u", slot);
        return;
    }

    Log("bone: %S +0x%zX%s slot %u: %u -> %u%s", CHARACTER_NAMES[ch], offset, object ? " (object)" : "", slot, before, value,
        rebuild ? ", rebuilt" : "");

    if (rebuild)
        RebuildController(controller);
}

bool GameResearchStandIn(int ch)
{
    return ch == CHAR_KLIFF ? g_researchPlayerLike != 0 : ch == CHAR_DAMIANE && g_researchNoBody != 0;
}

// Research (faceshape.cpp "facetest"): rebuilds the character (or the last
// player-like controller), with the holder the game passed or the
// controller's own (+0x138).
void GameResearchRebuild(int ch)
{
    uintptr_t controller = ResearchController(ch);
    uintptr_t holder = controller ? HolderOf(controller) : 0;
    Log("rebuild (research): controller %016llX, holder %016llX", (unsigned long long)controller, (unsigned long long)holder);

    if (controller)
        RebuildController(controller);
}
#endif // CC_RESEARCH

#if CC_RESEARCH
// Research (command.txt "bonegrow"): gives the character's customization
// object (the controller's +0x110) its 3072 bone values, as the game's reader
// does when a file has a bone section (rva 80EA60: the u16 array at +0x48
// grown with rva 4A59C0, the new entries 0, the count 0xC00). A character
// whose file has none has an empty array, and no bone of its is changed.
static const uintptr_t GROW_U16_RVA = 0x4A5A20;
static const uint8_t GROW_U16_START[] = { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x44, 0x8B, 0xF2, 0x48, 0x8B };
typedef void(__fastcall* GrowU16Fn)(void* array, uint32_t count);
static const uint32_t BONE_VALUES = 0xC00;

void GameResearchBoneGrow(int ch)
{
    uintptr_t controller = ResearchController(ch);
    uintptr_t object = 0;
    uint64_t counts[3] = {};

    if (!controller || !SafeRead(controller + 0x110, &object, 8) || !object || !SafeRead(object + 0x30, &counts[0], 8) ||
        !SafeRead(object + 0x40, &counts[1], 8) || !SafeRead(object + 0x50, &counts[2], 8) ||
        (uint32_t)counts[0] != DECORATION_COUNT || (uint32_t)counts[1] != 16)
    {
        Log("bonegrow: no customization object at the controller's +0x110");
        return;
    }

    uint8_t* grow = (uint8_t*)g_base + GROW_U16_RVA;

    if (memcmp(grow, GROW_U16_START, sizeof(GROW_U16_START)) != 0)
    {
        Log("bonegrow: the game's array grow is not at rva %llX (another game build)", (unsigned long long)GROW_U16_RVA);
        return;
    }

    uint32_t had = (uint32_t)counts[2];

    if (had < BONE_VALUES)
    {
        ((GrowU16Fn)grow)((void*)(object + 0x48), BONE_VALUES);
        uint16_t* values = *(uint16_t**)(object + 0x48);

        for (uint32_t i = had; i < BONE_VALUES; ++i)
            values[i] = 0;

        *(uint32_t*)(object + 0x50) = BONE_VALUES;
    }

    Log("bonegrow: %S customization %016llX: %u bone values (had %u) at %016llX", CHARACTER_NAMES[ch], (unsigned long long)object,
        *(uint32_t*)(object + 0x50), had, (unsigned long long)*(uintptr_t*)(object + 0x48));
}
#endif // CC_RESEARCH
