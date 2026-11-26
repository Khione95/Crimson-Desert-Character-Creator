// Character Creator by Khione
//
// Edit your character's appearance anywhere in the game.

#include "pch.h"
#include "addresses.h"
#include "commands.h"
#include "barbertabs.h"
#include "bodyfile.h"
#include "camera.h"
#include "game.h"
#include "glide.h"
#include "twohand.h"
#include "heels.h"
#include "headspare.h"
#include "presets.h"
#include "height.h"
#include "underwear.h"
#include "hotkeys.h"
#include "identity.h"
#include "lipsync.h"
#include "eyes.h"
#include "faceshape.h"
#include "log.h"
#include "parttable.h"
#include "menu.h"
#include "overlay.h"
#include "profile.h"
#include "switches.h"
#include "data_pack.h"
#include "version.h"

#include <stdio.h>
#include <string.h>
#include <tlhelp32.h>

static HMODULE g_module = NULL;

// The ASI loader is also picked up by helper programs in the game folder.
// Only the game itself should run this plugin.
static bool IsGameProcess()
{
    char path[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, path, MAX_PATH);

    const char* name = strrchr(path, '\\');
    name = name ? name + 1 : path;

    return _stricmp(name, "CrimsonDesert.exe") == 0;
}

// The folder of the .asi.
static void PluginFolder(char* out, size_t size)
{
    GetModuleFileNameA(g_module, out, (DWORD)size);

    char* slash = strrchr(out, '\\');

    if (slash)
        *slash = 0;
}

// <folder of the .asi>\CharacterCreator
static void DataFolder(char* out, size_t size)
{
    PluginFolder(out, size);
    strcat_s(out, size, "\\CharacterCreator");
    CreateDirectoryA(out, NULL);
}


// Which build of the game this is, for bug reports: the executable's link
// time stamp and image size (the same for everyone on one game version).
static void LogGameBuild()
{
    const BYTE* base = (const BYTE*)GetModuleHandleA(NULL);
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    Log("%s %s, game build %08lX / %08lX", PLUGIN_NAME, PLUGIN_VERSION,
        (unsigned long)nt->FileHeader.TimeDateStamp, (unsigned long)nt->OptionalHeader.SizeOfImage);
}

// The other plugins in the game (.asi), one line each: what the plugin shares the game
// with tells most about a player's trouble. A second Character Creator among them (an
// older file name left behind) is named as such: both would change the same characters.
static void LogOtherPlugins()
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());

    if (snapshot == INVALID_HANDLE_VALUE)
        return;

    MODULEENTRY32W module = {};
    module.dwSize = sizeof(module);
    int others = 0;

    for (BOOL more = Module32FirstW(snapshot, &module); more; more = Module32NextW(snapshot, &module))
    {
        size_t length = wcslen(module.szModule);

        if (module.hModule == g_module || length < 4 || _wcsicmp(module.szModule + length - 4, L".asi") != 0)
            continue;

        wchar_t lower[MAX_MODULE_NAME32 + 1];
        wcscpy_s(lower, module.szModule);
        _wcslwr_s(lower);
        ++others;

        if (wcsstr(lower, L"charactercreator") || wcsstr(lower, L"character creator") || wcsstr(lower, L"charactercustomization"))
            Log("ANOTHER COPY (or an older version) of the plugin is loaded too: %S - remove it, the two change the same characters", module.szExePath);
        else
            Log("other plugin: %S", module.szModule);
    }

    CloseHandle(snapshot);

    if (!others)
        Log("other plugins: none");
}

static DWORD WINAPI MainThread(LPVOID)
{
    char folder[MAX_PATH];
    DataFolder(folder, sizeof(folder));

    char logPath[MAX_PATH];
    sprintf_s(logPath, "%s\\CharacterCreator.log", folder);

    // One copy of the plugin a game: a second one (an older "Character Creator.asi" left
    // next to this one, or both editions installed) would hook the same functions, apply
    // its own look to the same characters and start this log anew. The second one to
    // start does nothing but add a line to the first one's log.
    char mutexName[64];
    sprintf_s(mutexName, "Local\\CharacterCreatorEnhanced.%lu", GetCurrentProcessId());
    HANDLE only = CreateMutexA(NULL, FALSE, mutexName);

    if (only && GetLastError() == ERROR_ALREADY_EXISTS)
    {
        char path[MAX_PATH] = "";
        GetModuleFileNameA(g_module, path, MAX_PATH);
        Sleep(2000);    // the first copy's log is open by now

        FILE* log = _fsopen(logPath, "a", _SH_DENYNO);

        if (log)
        {
            fprintf(log, "ANOTHER COPY of the plugin is in the game's folder and was not started: %s (%s %s) - remove one of the two\n", path,
                    PLUGIN_NAME, PLUGIN_VERSION);
            fclose(log);
        }

        return 0;
    }

    LogOpen(logPath);
    Log("Character Creator starting");

#if CC_RESEARCH
    // Before the game loads its customization files (the bone list).
    EyesResearchEarly(folder);
#endif
    SwitchesLoad(folder);

    char pluginFolder[MAX_PATH];
    PluginFolder(pluginFolder, sizeof(pluginFolder));

#if CC_BARBER
    FixesLoad(pluginFolder);
#else
    HotkeysLoad(pluginFolder);

    // Before the game creates its swap chain.
    if (!PartDisabled("overlay"))
        OverlayEarlyInit();
#endif

    DataPackUnpack(g_module, folder);

    // Give the game time to unpack and initialise before touching it.
    Sleep(5000);
    LogGameBuild();
    LogOtherPlugins();

    // Where the game's functions are: known on this game build, looked up on
    // others (a game update).
    AddressesInit();

    // Which mod serves each of the package's game files (other mods replace the same ones).
    if (!PartDisabled("filecheck"))
        PackageFilesCheck();

    // On a game version the plugin does not know, nothing of the game is
    // touched; the editor still opens and says so.
    bool gameReady = !PartDisabled("controller") && GameInit();

    if (!PartDisabled("controller") && !gameReady)
    {
#if CC_BARBER
        Log("this game version is not supported by " PLUGIN_NAME " " PLUGIN_VERSION " - nothing of the game is changed");
#else
        Log("this game version is not supported by " PLUGIN_NAME " " PLUGIN_VERSION " - the editor only shows a notice");
#endif
        MenuSetUnsupported();
    }

    ProfileInit(folder);
    PresetsInit(folder);

    // Body Shape is baked into the shape files DMM serves (bodyfile.h) before
    // a save loads, with the values last set: the game's folder is two up.
    char game[MAX_PATH];
    strcpy_s(game, folder);

    for (int up = 0; up < 2; ++up)
        if (char* slash = strrchr(game, '\\'))
            *slash = 0;

    BodyFileInit(game, folder);
    HeadSpareInit(folder);
    BodyShapeStart(folder);
    CommandsInit(folder);
    MenuInit(folder);
#if CC_BARBER
    // The look is the one the barber gave, kept in the game's save: no saved
    // look of the plugin's (the Anywhere edition's choices) is put over it.
    Log("Barber edition: the look is changed at the game's barber - no editor, no saved look of its own");
#else
    ProfileLoad();
#endif
    LipSyncInit();

    if (gameReady && !PartDisabled("glide") && FixEnabled("Glide"))
        GlideInit();
    else if (gameReady && !FixEnabled("Glide"))
        Log("glide: off in CharacterCreator.ini ([Fixes] Glide = 0) - characters glide as their gender does");

    if (gameReady && !PartDisabled("twohand") && FixEnabled("TwoHandGrip"))
        TwoHandInit();
    else if (gameReady && !FixEnabled("TwoHandGrip"))
        Log("two-handed grip: off in CharacterCreator.ini ([Fixes] TwoHandGrip = 0)");

    if (gameReady && !PartDisabled("height"))
        HeightInit();

    if (gameReady && !PartDisabled("underwear"))
        UnderwearInit();

    if (gameReady && !PartDisabled("underwear") && FixEnabled("HeelFix"))
        HeelsInit();
    else if (gameReady && !FixEnabled("HeelFix"))
        Log("heels: off in CharacterCreator.ini ([Fixes] HeelFix = 0)");
    else if (gameReady)
        Log("heels: off with the underwear part (disable.txt underwear): the fix finds her parts through it");

    bool cameraHeight = gameReady && !PartDisabled("camera") && FixEnabled("CameraHeight");

    if (cameraHeight)
        CameraHeightInit();
    else if (gameReady && !FixEnabled("CameraHeight"))
        Log("camera height: off in CharacterCreator.ini ([Fixes] CameraHeight = 0)");

#if CC_BARBER
    if (gameReady && !PartDisabled("barbertabs"))
        BarberTabsInit();

    while (true)
    {
        CommandsPoll();
        if (!PartDisabled("table"))
            IdentityPoll();
        MenuPoll();

        if (gameReady)
            GameMainThreadPoll();

        if (gameReady && !PartDisabled("barbertabs"))
            BarberTabsPoll();
        if (gameReady)
            FacePoll();
        if (cameraHeight)
            CameraHeightPoll();
        Sleep(100);
    }
#else
    if (!PartDisabled("overlay") && OverlayInit())
        OverlaySetCallbacks(MenuDraw, MenuKey);

    DWORD lastSave = GetTickCount();
    bool keyDown[CHARACTER_COUNT] = {};

    while (true)
    {
        CommandsPoll();
        if (!PartDisabled("table"))
            IdentityPoll();
        MenuPoll();

        if (gameReady)
            GameMainThreadPoll();

        if (gameReady)
            FacePoll();
        if (cameraHeight)
            CameraHeightPoll();

        // F6 / F7 / F8 (CharacterCreator.ini) open and close the editor for
        // Kliff / Damiane / Oongka. Uses the "is down" bit: the "pressed since
        // last call" bit is shared between programs.
        for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        {
            bool down = HotkeyDown(ch);

            if (down && !keyDown[ch])
                MenuToggle(ch);

            keyDown[ch] = down;
        }

        // Open but not drawable (frame generation): closed, so the game has its keys.
        if (OverlayCloseAsked())
            MenuCloseKeeping();

        DWORD now = GetTickCount();

        // While the editor is open changes are only a preview; they are
        // saved when kept (Space / Enter) and dropped with Esc.
        if (now - lastSave >= 2000 && !OverlayVisible())
        {
            ProfileSaveIfChanged();
            lastSave = now;
        }

        Sleep(100);
    }
#endif

    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved)
{
    (void)reserved;

    if (reason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        g_module = hModule;

        if (!IsGameProcess())
            return TRUE;

        HANDLE thread = CreateThread(NULL, 0, MainThread, NULL, 0, NULL);

        if (thread)
            CloseHandle(thread);
    }

    return TRUE;
}
