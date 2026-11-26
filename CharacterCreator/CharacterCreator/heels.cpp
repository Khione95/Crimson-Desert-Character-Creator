#include "pch.h"
#include "heels.h"
#include "game.h"
#include "identity.h"
#include "log.h"
#include "underwear.h"
#include "addresses.h"

#include <string.h>

// Game 6AF5D198: the parts' update (rcx the parts) builds the skeleton
// modifiers again when the byte at +0x181 is set, and clears it (0x30D94EC:
// cmp byte ptr [rbx+0x181], 0 / mov byte ptr [rbx+0x181], 0 / call 0x30DCE60).
// The parts: the visual object's +0x130, [0], +8, +0xB0 (as the barber's own
// part lists, underwear.cpp).
static const uintptr_t FLAG_CHECK = 0x30D94EC;
static const unsigned char FLAG_CHECK_BYTES[] = { 0x80, 0xBB, 0x81, 0x01, 0x00, 0x00, 0x00 };
static const uintptr_t REBUILD = 0x30DCE60;
static const unsigned char REBUILD_START[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x48, 0x89, 0x7C, 0x24, 0x18 };
static const size_t REBUILD_FLAG = 0x181;
static const unsigned long AFTER_BUILD_MS = 2000;

struct Watched
{
    uintptr_t controller;
    uintptr_t visibility;   // the parts' last build, as underwear.cpp saw it
    unsigned long dueAt;
};

static const int WATCHED_MAX = 16;
static Watched g_watched[WATCHED_MAX];
static int g_watchedNext = 0;
static bool g_ready = false;

void HeelsInit()
{
    const uint8_t* base = (const uint8_t*)GetModuleHandleW(NULL);

    __try
    {
        // The rebuild is neither hooked nor called here: another plugin's hook on it is fine.
        g_ready = memcmp(base + FLAG_CHECK, FLAG_CHECK_BYTES, sizeof(FLAG_CHECK_BYTES)) == 0 &&
            CodeUsable(base + REBUILD, REBUILD_START, sizeof(REBUILD_START), "heels (the parts' rebuild)");
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        g_ready = false;
    }

    Log(g_ready ? "heels: on (a woman's heel offsets are built again a moment after her parts are)"
                : "heels: another game build - the heel fix is off");
}

// The parts, if the visual object still leads back to this controller (as
// underwear.cpp found it): memory freed and used again reads without a fault.
static uintptr_t PartsOf(uintptr_t visibility, uintptr_t controller)
{
    __try
    {
        uintptr_t visual = *(uintptr_t*)(visibility + 0x88);

        if (!visual || *(uintptr_t*)(*(uintptr_t*)(visual + 0xB8) + 0x20) != controller)
            return 0;

        return *(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(*(uintptr_t*)(visual + 0x130)) + 8) + 0xB0);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return 0;
    }
}

static bool SetFlag(uintptr_t parts)
{
    __try
    {
        *(volatile uint8_t*)(parts + REBUILD_FLAG) = 1;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void HeelsUpdate(uintptr_t controller, int ch, bool preview, unsigned long now)
{
    if (!g_ready)
        return;

    // The body she has now: built as, or (before the parser has run) as chosen.
    int gender = 0, race = 0;

    if (!IdentityLoaded(ch, &gender, &race))
        IdentityChosen(ch, &gender, &race);

    if (gender != GENDER_FEMALE)
        return;

    Watched* w = NULL;

    for (int i = 0; i < WATCHED_MAX && !w; ++i)
        if (g_watched[i].controller == controller)
            w = &g_watched[i];

    if (!w)
    {
        w = &g_watched[g_watchedNext];
        g_watchedNext = (g_watchedNext + 1) % WATCHED_MAX;
        *w = {};
        w->controller = controller;
    }

    // Her parts were built again: the offsets a moment later, once they are on.
    uintptr_t visibility = UnderwearVisibilityOf(controller);

    if (visibility && visibility != w->visibility)
    {
        w->visibility = visibility;
        w->dueAt = now + AFTER_BUILD_MS;
    }

    if (!w->dueAt || (long)(now - w->dueAt) < 0)
        return;

    // Only the build the controller still has (not one gone meanwhile).
    w->dueAt = 0;

    if (!visibility || visibility != w->visibility)
        return;

    uintptr_t parts = PartsOf(visibility, controller);

    if (parts && SetFlag(parts))
        Log("heels: %S's heel offsets built again (%s, parts %p)", CHARACTER_NAMES[ch], preview ? "preview" : "character", (void*)parts);
}
