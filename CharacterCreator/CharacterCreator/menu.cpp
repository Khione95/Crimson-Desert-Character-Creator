#include "pch.h"
#include "menu.h"
#include "camera.h"
#include "eyes.h"
#include "faceshape.h"
#include "game.h"
#include "headspare.h"
#include "hotkeys.h"
#include "identity.h"
#include "log.h"
#include "menu_data.h"
#include "presets.h"
#include "profile.h"
#include "underwear.h"

#include <stdio.h>
#include <string>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------
// Tabs
// ---------------------------------------------------------------------------

enum PageKind
{
    PAGE_GENDER,
    PAGE_RACE,
    PAGE_MESH,      // pick a mesh option (target = mesh slot)
    PAGE_COLOR,     // pick a palette colour (target = decoration index)
    PAGE_TYPE,      // pick a texture type such as a tattoo (target = decoration index)
    PAGE_SLIDERS,   // adjust one or more values (sliders[])
    PAGE_EYES,      // pick an eye colour (see eyes.h)
    PAGE_PRESET_LOAD,   // put a preset slot's look on (see presets.h)
    PAGE_PRESET_SAVE,   // the slot the look is kept in when the editor closes
};

struct Page
{
    const wchar_t* label;
    PageKind kind;
    int target;
    const wchar_t* itemWord;        // "Hair" -> items are called "Hair 1", "Hair 2", ...
    int sliders[6];
    const wchar_t* sliderNames[6];
    int sliderCount;
};

struct Tab
{
    const wchar_t* label;
    Page pages[12];
    int pageCount;
};

// A slider that is not an appearance value: the height (see identity.h).
static const int SLIDER_HEIGHT = -1;
static const int SLIDER_HEAD_SIZE = -2;
static const int SLIDER_UNDERWEAR = -3;

// Face Shape sliders (faceshape.h): SLIDER_FACE - n is slider n of
// faceshape_data.inc (tools/face_sliders.py, the same order and names).
static const int SLIDER_FACE = -100;
#define FACE(n) (SLIDER_FACE - (n))

// Body Shape sliders the same way (SLIDER_BODY - n).
static const int SLIDER_BODY = -200;
#define BODYSHAPE(n) (SLIDER_BODY - (n))

static bool IsFaceSlider(int index)
{
    return index <= SLIDER_FACE && index > SLIDER_BODY;
}

static bool IsBodySlider(int index)
{
    return index <= SLIDER_BODY;
}

// Decoration indices come from the game's decorationparam_player.xml
// (6 hairBaseColor, 22 skinColor, ...).
static const Tab TABS[] =
{
    { L"Gender", { { L"Gender", PAGE_GENDER } }, 1 },
    { L"Race", { { L"Race", PAGE_RACE } }, 1 },
    { L"Body", {
        { L"Body", PAGE_MESH, MESH_BODY, L"Body" },
        { L"Skin colour", PAGE_COLOR, 22 },
        // Brightness and subsurface (24, 25) are new in the 2026-10-30 update.
        { L"Skin look", PAGE_SLIDERS, 0, NULL, { 23, 24, 25 }, { L"Shine", L"Brightness", L"Subsurface" }, 3 } }, 3 },
    { L"Height", { { L"Height", PAGE_SLIDERS, 0, NULL, { SLIDER_HEIGHT, SLIDER_HEAD_SIZE }, { L"Height", L"Head size" }, 2 } }, 1 },
    { L"Head", { { L"Head", PAGE_MESH, MESH_HEAD, L"Head" } }, 1 },
    { L"Face Details", { { L"Face details", PAGE_MESH, MESH_WHISKERS, L"Details" } }, 1 },
    { L"Face Shape", {
        { L"Face", PAGE_SLIDERS, 0, NULL, { FACE(0), FACE(1), FACE(2), FACE(3), FACE(4), FACE(5) },
            { L"Face width", L"Jaw width", L"Jaw height", L"Cheekbone width", L"Cheekbone height", L"Cheek fullness" }, 6 },
        { L"Chin", PAGE_SLIDERS, 0, NULL, { FACE(6), FACE(7), FACE(8) }, { L"Chin length", L"Chin width", L"Chin forward" }, 3 },
        { L"Nose", PAGE_SLIDERS, 0, NULL, { FACE(9), FACE(10), FACE(11), FACE(12) },
            { L"Nose length", L"Nose height", L"Nose width", L"Nose bridge" }, 4 },
        { L"Mouth", PAGE_SLIDERS, 0, NULL, { FACE(13), FACE(14), FACE(15), FACE(16) },
            { L"Mouth width", L"Mouth height", L"Upper lip", L"Lower lip" }, 4 },
        { L"Eyes", PAGE_SLIDERS, 0, NULL, { FACE(17), FACE(18), FACE(19), FACE(20) },
            { L"Eye spacing", L"Eye height", L"Eye size", L"Eye depth" }, 4 },
        { L"Brows and ears", PAGE_SLIDERS, 0, NULL, { FACE(21), FACE(22), FACE(23) },
            { L"Brow height", L"Brow depth", L"Ears out" }, 3 } }, 6 },
    { L"Body Shape", {
        { L"Body", PAGE_SLIDERS, 0, NULL, { BODYSHAPE(19), BODYSHAPE(20) }, { L"Weight", L"Muscle" }, 2 },
        { L"Chest", PAGE_SLIDERS, 0, NULL, { BODYSHAPE(0), BODYSHAPE(1), BODYSHAPE(2), BODYSHAPE(3) },
            { L"Chest / bust size", L"Bust shape (women)", L"Bust sides (women)", L"Upper chest" }, 4 },
        { L"Arms", PAGE_SLIDERS, 0, NULL, { BODYSHAPE(4), BODYSHAPE(5), BODYSHAPE(13), BODYSHAPE(14), BODYSHAPE(15), BODYSHAPE(6) },
            { L"Shoulders", L"Upper arms", L"Biceps", L"Triceps", L"Forearms", L"Neck" }, 6 },
        { L"Torso", PAGE_SLIDERS, 0, NULL, { BODYSHAPE(21), BODYSHAPE(7), BODYSHAPE(8), BODYSHAPE(9), BODYSHAPE(10) },
            { L"Back", L"Waist", L"Belly", L"Hips", L"Glutes" }, 5 },
        { L"Legs", PAGE_SLIDERS, 0, NULL, { BODYSHAPE(11), BODYSHAPE(16), BODYSHAPE(17), BODYSHAPE(18), BODYSHAPE(12) },
            { L"Thighs", L"Quads", L"Outer thighs", L"Inner thighs", L"Calves" }, 5 } }, 5 },
    { L"Hair", {
        { L"Hair", PAGE_MESH, MESH_HAIR, L"Hair" },
        { L"Hair colour", PAGE_COLOR, 6 },
        { L"Hair length", PAGE_SLIDERS, 0, NULL, { 0, 1, 2 }, { L"Length 1", L"Length 2", L"Length 3" }, 3 },
        // Brightness (112, since the 2026-10-30 update) is the beard's,
        // eyebrows' and eyelashes' too.
        { L"Hair shine", PAGE_SLIDERS, 0, NULL, { 5, 112 }, { L"Shine", L"Brightness" }, 2 },
        // Tips and inner hair in their own colour: only on hair whose material
        // takes them (_hairTailColor, _hairInnerColor: the update's women's
        // hair 0524, 0525 and 0010_06). Before it no hair had them.
        { L"Hair tip colour", PAGE_COLOR, 9 },
        { L"Inner hair colour", PAGE_COLOR, 12 },
        { L"Two-tone", PAGE_SLIDERS, 0, NULL, { 7, 8, 10, 11 },
            { L"Tips", L"Tip length", L"Inner", L"Inner amount" }, 4 } }, 7 },
    { L"Beard", {
        { L"Beard", PAGE_MESH, MESH_BEARD, L"Beard" },
        { L"Beard colour", PAGE_COLOR, 32 },
        { L"Beard length", PAGE_SLIDERS, 0, NULL, { 29 }, { L"Length" }, 1 } }, 3 },
    // No eyebrow type or makeup pages: the eyebrow makeup type (41) has no
    // palette in the game's list, so the game stores 0 whatever is chosen, and
    // the makeup's colour and sliders (42-46) show nothing without a type.
    { L"Eyebrow", {
        { L"Eyebrow colour", PAGE_COLOR, 50 },
        { L"Eyebrow length", PAGE_SLIDERS, 0, NULL, { 47 }, { L"Length" }, 1 } }, 2 },
    { L"Face Tattoo", {
        { L"Face tattoo", PAGE_TYPE, 63, L"Tattoo" },
        { L"Tattoo colour", PAGE_COLOR, 71 },
        { L"Tattoo opacity", PAGE_SLIDERS, 0, NULL, { 69, 70 }, { L"Opacity", L"Gloss" }, 2 },
        { L"Tattoo placement", PAGE_SLIDERS, 0, NULL, { 64, 65, 66, 67, 68 },
            { L"Left / right", L"Up / down", L"Rotation", L"Width", L"Height" }, 5 } }, 4 },
    { L"Body Tattoo", {
        { L"Body tattoo", PAGE_TYPE, 114, L"Tattoo" },
        { L"Tattoo colour", PAGE_COLOR, 122 },
        { L"Tattoo opacity", PAGE_SLIDERS, 0, NULL, { 120, 121 }, { L"Opacity", L"Gloss" }, 2 },
        { L"Tattoo placement", PAGE_SLIDERS, 0, NULL, { 115, 116, 117, 118, 119 },
            { L"Left / right", L"Up / down", L"Rotation", L"Width", L"Height" }, 5 } }, 4 },
    // The 2026-10-30 update gave the eye material iris brightness (111) and a
    // real iris size (101), and the iris colour (104) the main palette. Before
    // it, any iris colour gave a pale iris; "Iris tint" tries the game's own.
    { L"Eye Colour", {
        { L"Eye colour", PAGE_EYES },
        { L"Iris tint", PAGE_COLOR, 104 },
        { L"Iris", PAGE_SLIDERS, 0, NULL, { 111, 100, 101, 97 }, { L"Brightness", L"Tint strength", L"Size", L"Pupil size" }, 4 },
        // The eye files have 8 materials since the update, one per iris
        // texture: the game's iris type (99) may pick among them (test).
        { L"Iris pattern", PAGE_TYPE, 99, L"Pattern" } }, 4 },
    // The dye shows mostly on the lighter tips; dark colours barely change
    // them. 85 was the length (it did nothing), since the 2026-10-30 update
    // the opacity.
    { L"Eyelashes", {
        { L"Eyelash colour", PAGE_COLOR, 86 },
        { L"Eyelash opacity", PAGE_SLIDERS, 0, NULL, { 85 }, { L"Opacity" }, 1 } }, 2 },
    { L"Scars", {
        { L"Face scar", PAGE_TYPE, 13, L"Scar" },
        { L"Face scar colour", PAGE_COLOR, 21 },
        { L"Face scar placement", PAGE_SLIDERS, 0, NULL, { 19, 14, 15, 16, 17, 18 },
            { L"Opacity", L"Left / right", L"Up / down", L"Rotation", L"Width", L"Height" }, 6 },
        { L"Body scar", PAGE_TYPE, 132, L"Scar" },
        { L"Body scar colour", PAGE_COLOR, 140 },
        { L"Body scar placement", PAGE_SLIDERS, 0, NULL, { 138, 133, 134, 135, 136, 137 },
            { L"Opacity", L"Left / right", L"Up / down", L"Rotation", L"Width", L"Height" }, 6 } }, 6 },
    { L"Paint & Dirt", {
        { L"Face paint", PAGE_TYPE, 72, L"Paint" },
        { L"Face paint colour", PAGE_COLOR, 80 },
        { L"Face paint placement", PAGE_SLIDERS, 0, NULL, { 78, 73, 74, 75, 76, 77 },
            { L"Opacity", L"Left / right", L"Up / down", L"Rotation", L"Width", L"Height" }, 6 },
        { L"Body paint", PAGE_TYPE, 123, L"Paint" },
        { L"Body paint colour", PAGE_COLOR, 131 },
        { L"Body paint placement", PAGE_SLIDERS, 0, NULL, { 129, 124, 125, 126, 127, 128 },
            { L"Opacity", L"Left / right", L"Up / down", L"Rotation", L"Width", L"Height" }, 6 } }, 6 },
    // Face makeup shows on heads whose material has the makeup mask
    // (_faceMaskTexture: Damiane's own head phw_00_head_00_0111, 0552, the
    // man's 0604; the game's barber has makeup since the 2026-10-30 update).
    // It is only taken in when the head is built: a change rebuilds the head.
    { L"Lips", {
        { L"Lipstick", PAGE_TYPE, 156, L"Lipstick" },
        { L"Lipstick colour", PAGE_COLOR, 158 },
        { L"Lip detail", PAGE_TYPE, 159, L"Detail" },
        { L"Lip detail colour", PAGE_COLOR, 161 },
        { L"Lip strength", PAGE_SLIDERS, 0, NULL, { 157, 182, 160, 183 },
            { L"Lipstick", L"Lipstick gloss", L"Detail", L"Detail gloss" }, 4 } }, 5 },
    { L"Eyeliner", {
        { L"Eyeliner", PAGE_TYPE, 150, L"Eyeliner" },
        { L"Eyeliner colour", PAGE_COLOR, 152 },
        { L"Lower eyeliner", PAGE_TYPE, 153, L"Eyeliner" },
        { L"Lower eyeliner colour", PAGE_COLOR, 155 },
        { L"Eyeliner strength", PAGE_SLIDERS, 0, NULL, { 151, 154 },
            { L"Eyeliner", L"Lower eyeliner" }, 2 } }, 5 },
    // The barber's Eye A, B, C and Gloss: the lid's eyeshadow, the one above
    // it, the one under the eye, and glitter.
    { L"Eyeshadow", {
        { L"Eyeshadow", PAGE_TYPE, 172, L"Eyeshadow" },
        { L"Eyeshadow colour", PAGE_COLOR, 176 },
        { L"Upper eyeshadow", PAGE_TYPE, 167, L"Eyeshadow" },
        { L"Upper eyeshadow colour", PAGE_COLOR, 171 },
        { L"Under-eye shadow", PAGE_TYPE, 162, L"Shadow" },
        { L"Under-eye shadow colour", PAGE_COLOR, 166 },
        { L"Glitter", PAGE_TYPE, 177, L"Glitter" },
        { L"Glitter colour", PAGE_COLOR, 181 },
        { L"Eyeshadow strength", PAGE_SLIDERS, 0, NULL, { 173, 168, 163, 178 },
            { L"Eyeshadow", L"Upper", L"Under-eye", L"Glitter" }, 4 },
        { L"Eyeshadow gloss", PAGE_SLIDERS, 0, NULL, { 174, 169, 164, 179 },
            { L"Eyeshadow", L"Upper", L"Under-eye", L"Glitter" }, 4 },
        { L"Eyeshadow shimmer", PAGE_SLIDERS, 0, NULL, { 175, 170, 165, 180 },
            { L"Eyeshadow", L"Upper", L"Under-eye", L"Glitter" }, 4 } }, 11 },
    { L"Makeup", {
        { L"Blush", PAGE_TYPE, 147, L"Blush" },
        { L"Blush colour", PAGE_COLOR, 149 },
        { L"Highlighter", PAGE_TYPE, 141, L"Highlighter" },
        { L"Highlighter colour", PAGE_COLOR, 143 },
        { L"Contour", PAGE_TYPE, 144, L"Contour" },
        { L"Contour colour", PAGE_COLOR, 146 },
        { L"Face makeup strength", PAGE_SLIDERS, 0, NULL, { 148, 142, 145 },
            { L"Blush", L"Highlighter", L"Contour" }, 3 } }, 7 },
    { L"Underwear", { { L"Underwear", PAGE_SLIDERS, 0, NULL, { SLIDER_UNDERWEAR }, { L"Hide underwear" }, 1 } }, 1 },
    // Last: left out with PRESETS_ON off.
    { L"Presets", { { L"Load", PAGE_PRESET_LOAD }, { L"Save to", PAGE_PRESET_SAVE } }, 2 },
};

static const int MAKEUP_FIRST = 141, MAKEUP_LAST = 183;

static const int TAB_COUNT = sizeof(TABS) / sizeof(TABS[0]) - (PRESETS_ON ? 0 : 1);
static const int GRID_COLUMNS = 3;
static const int TAB_ROWS = 4;

// The panel's width (at 1080 lines; it scales with the screen height). It
// stays within the right third of a 16:9 screen, clear of the character.
static const float PANEL_WIDTH = 600.0f, PANEL_FADE = 90.0f;

// The third is a woman who keeps the male animations (see identity.h).
static const wchar_t* GENDERS[] = { L"Male", L"Female", L"Female (male animations)" };
static const int GENDER_CHOICE_FEMALE_MALE_MOVES = 2;
static const wchar_t* RACES[] = { L"Human", L"Orc", L"Dwarf", L"Goblin" };

// Body/head file prefixes for [race][gender].
static const char* RACE_CODES[4][2] = {
    { "phm", "phw" }, { "pom", "pow" }, { "pdm", "pdw" }, { "pgm", "pgw" } };

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------

struct Item
{
    std::wstring label;
    std::wstring icon;
    int value;
    bool hasColor;
    uint8_t r, g, b;
};

static MenuData g_data;
static bool g_dataLoaded = false;
static char g_folder[MAX_PATH];

static SRWLOCK g_lock = SRWLOCK_INIT;
static int g_char = CHAR_KLIFF;    // whose look the menu edits (F6 / F7 / F8)
static int g_tab = 0;              // open on the first tab (Gender)
static int g_page[TAB_COUNT] = {};
static int g_sliderRow = 0;
static int g_scrollRow = 0;
static int g_gender = 0;
static int g_race = 0;
static Appearance g_view = {};     // what the menu shows as current

// For Esc: the look when the menu was opened.
static Appearance g_openDesired;
static AppearanceMask g_openMask;
static Appearance g_openActual;
static bool g_openPartsKnown, g_openValuesKnown;   // the game had the character (and their values)
static AppearanceMask g_touched;
static int g_openGender, g_openRace, g_openEyes, g_openHeight, g_openHeadSize;
static bool g_openFemaleMoves, g_openHideUnderwear;
static int g_openDetails;
static const int FACE_OPEN_MAX = 64;
static int g_openFace[FACE_OPEN_MAX];
static int g_openBody[FACE_OPEN_MAX];

// A notice shown for a while after the editor closes.
static const DWORD RESTART_NOTICE_MS = 6000;
static std::wstring g_restartNotice;
static DWORD g_restartNoticeAt = 0;

// G: the headgear off, then all armor, then everything on again, on the
// character while the editor is open (underwear.h); back on as it closes.
static int g_armorStep = 0;

// A game version the plugin does not know: the editor only shows a notice,
// and only the keys that close it do anything.
static bool g_unsupported = false;

// Presets, since the editor was opened: the Load page puts a slot on once the
// selection rests on it (a whole look rebuilds head and body); Save to is
// acted on when the editor closes with the changes kept.
static const DWORD PRESET_REST_MS = 700;
static int g_presetLoad, g_presetLoaded;  // the slot chosen; the one put on (0: none)
static DWORD g_presetLoadAt;
static bool g_presetPut;                  // a slot was put on: g_presetBefore is the look before
static Appearance g_presetBefore;
static int g_presetSave;
static bool g_presetFilled[PRESET_SLOTS + 1];
static DWORD g_presetFilledAt;

// ---------------------------------------------------------------------------
// Gender and race (see identity.h)
// ---------------------------------------------------------------------------

// Meshes must fit the skeleton the character was built with, otherwise the
// body is pulled out of shape. A newly chosen gender or race only counts
// after a restart, so filtering uses what the character loaded as (or, until
// the game has built them, what they are without the mod).
static void BuiltAs(int ch, int* gender, int* race)
{
    if (!IdentityLoaded(ch, gender, race))
        IdentityNative(ch, gender, race);
}

static int FilterGender()
{
    int gender, race;
    BuiltAs(g_char, &gender, &race);
    return gender;
}

static int FilterRace()
{
    int gender, race;
    BuiltAs(g_char, &gender, &race);
    return race;
}

static bool OptionFitsFor(const MeshOption& m, int gender, int race)
{
    const char* code = RACE_CODES[race][gender];

    switch (m.slot)
    {
    // The body must match the skeleton.
    case MESH_BODY:
        return m.race == code;

    // Every head of the gender, of any race ("phm", "pom", ... end in m for
    // men, w for women). Slot 5 holds heads too and follows the head.
    case MESH_HEAD:
    case MESH_WHISKERS:
        return m.race.size() == 3 && m.race[2] == code[2];

    // Every hair style and beard, for every race and gender. (The beard
    // slot's women's eyebrow entries are only the "None" option.)
    case MESH_HAIR:
        return true;

    case MESH_BEARD:
        return m.race != "phw";     // women start without one (see FitCharacter)
    }

    return true;
}

static bool OptionFits(const MeshOption& m)
{
    return OptionFitsFor(m, FilterGender(), FilterRace());
}

// The eye colour is taken in when the head is built, so it is applied by
// rebuilding it (face makeup only needs the game's Rebuild, as at the barber:
// no other head shows in between). The eyes are a part of the head (head_sub or
// eyeleft/right) that many heads share; the game only reads them again if the
// head shown for that moment has other eyes. Preferred: the nearest such head
// of the same race and gender, then of the same gender, then any.
// The player characters wear their own copies of the heads and eyes
// (private_eyes.py), which nobody else keeps loaded: once the head shown has
// other eyes, the game lets go of them and reads them again on the way back.

static std::string EyesOf(int ch, int head)
{
    for (const MeshOption& m : g_data.meshes)
        if (m.slot == MESH_HEAD && m.index[ch] == head)
            return m.eyes;

    return std::string();
}

static int OtherHead(int ch, int current)
{
    uint32_t loaded = GameMeshOptionCount(ch, MESH_HEAD);
    std::string currentEyes = EyesOf(ch, current);

    int gender, race;
    BuiltAs(ch, &gender, &race);
    int away = -1, awayRank = 99;

    for (const MeshOption& m : g_data.meshes)
    {
        int index = m.index[ch];

        if (m.slot != MESH_HEAD || index == current || (loaded && (uint32_t)index >= loaded))
            continue;

        // A head without known eyes may be no head at all (the game's list
        // has an eyebrow part among Damiane's heads): switching to it does
        // nothing.
        bool otherEyes = !m.eyes.empty() && m.eyes != currentEyes;
        bool fits = OptionFitsFor(m, gender, race);
        bool sameGender = false;

        for (int r = 0; r < 4 && !sameGender; ++r)
            sameGender = OptionFitsFor(m, gender, r);

        int rank = otherEyes ? (fits ? 0 : sameGender ? 1 : 2) : (fits ? 3 : 4);

        if (rank < awayRank || (rank == awayRank && abs(index - current) < abs(away - current)))
        {
            away = index;
            awayRank = rank;
        }
    }

    return away;
}

bool MenuOptionFits(int ch, int slot, int option)
{
    int gender, race, ownGender, ownRace;
    BuiltAs(ch, &gender, &race);
    IdentityNative(ch, &ownGender, &ownRace);

    if (gender == ownGender && race == ownRace)
        return true;

    if (slot == MESH_BEARD && gender == GENDER_FEMALE)
        return false;

    for (const MeshOption& m : g_data.meshes)
        if (m.slot == slot && m.index[ch] == option)
            return OptionFitsFor(m, gender, race);

    return true;
}

int MenuFittingOptions(int ch, int slot, uint8_t* out, int room)
{
    int gender, race, count = 0;
    BuiltAs(ch, &gender, &race);

    // Women start without a beard, and the barber offers them none.
    if (slot == MESH_BEARD && gender == GENDER_FEMALE)
        return 0;

    for (const MeshOption& m : g_data.meshes)
    {
        if (m.slot != slot || !m.shown || !OptionFitsFor(m, gender, race) || m.index[ch] < 0 || m.index[ch] >= 255 || count >= room)
            continue;

        int at = count++;

        for (; at > 0 && out[at - 1] > m.index[ch]; --at)
            out[at] = out[at - 1];

        out[at] = (uint8_t)m.index[ch];
    }

    return count;
}

int MenuAwayHead(int ch, int head)
{
    int spare = HeadSpare(ch, head, true);
    return spare >= 0 ? spare : OtherHead(ch, head);
}

// The game's head chooser (on its thread) and the editor's reload: only a
// spare already made the head (faceshape.cpp makes it ahead), no file written.
static int ChooseAwayHead(int ch, int current)
{
    int spare = HeadSpareReady(ch, current);
    return spare >= 0 ? spare : OtherHead(ch, current);
}

static void ReloadHead()
{
    GameReloadHead(g_char, HEAD_AWAY_MS, ChooseAwayHead(g_char, g_view.mesh[MESH_HEAD]));
}

// ---------------------------------------------------------------------------
// Items of a page
// ---------------------------------------------------------------------------

// The game does not treat 255 as "none" in a slot that has options: it falls
// back to option 0 (a beard). "No beard" is the "none" entry the mod's lists
// have in the beard slot: the game's empty part, which shows nothing (the
// game crashed on options without meshes). It was a model without a part, the
// women's eyebrow, then a men's eyebrow model; DMM 4.6.4 refuses a list naming
// what no part table has (tools/names.py).
static const char* const NO_BEARD_MESH = "cd_phm_00_bag_belt_empty";
static const char* const NO_BEARD_MESH_OLD = "phm_00_eyebrow_00_0004";

static int NoneOption(int ch, int slot)
{
    for (const MeshOption& m : g_data.meshes)
        if (m.slot == slot && (m.mesh == "-" || (slot == MESH_BEARD && (m.mesh == NO_BEARD_MESH || m.mesh == NO_BEARD_MESH_OLD))))
            return m.index[ch];

    return MESH_NONE;
}

static bool IsNone(int ch, int slot, int value)
{
    return value == MESH_NONE || value == NoneOption(ch, slot);
}

static const wchar_t* TabLabel(const Tab& tab)
{
    return tab.label;
}

static const wchar_t* PageLabel(const Tab& tab, int page)
{
    return tab.pages[page].label;
}

static const wchar_t* ItemWord(const Tab& tab, const Page& page)
{
    (void)tab;
    return page.itemWord;
}

static const Page& CurrentPage()
{
    return TABS[g_tab].pages[g_page[g_tab]];
}

static std::wstring UiIcon(const char* key)
{
    auto it = g_data.uiIcons.find(key);
    return it == g_data.uiIcons.end() ? L"" : it->second;
}

// The palette of a setting for the editor's character, -1 if none.
static int PaletteOf(int index)
{
    const DecorationParam& p = g_data.params[index];
    int own = g_data.ownPalette[g_char][index];
    return !p.known ? -1 : own >= 0 ? own : p.palette;
}

// Which preset slots hold a look: looked at again now and then (another
// race or gender chosen, a slot saved).
static void SeePresetSlots()
{
    DWORD now = GetTickCount();

    if (g_presetFilledAt && now - g_presetFilledAt < 1000)
        return;

    g_presetFilledAt = now | 1;

    for (int slot = 1; slot <= PRESET_SLOTS; ++slot)
        g_presetFilled[slot] = PresetFilled(g_char, slot);
}

static void BuildItems(const Page& page, std::vector<Item>* items, int* selected)
{
    items->clear();
    *selected = -1;
    wchar_t label[128];

    switch (page.kind)
    {
    case PAGE_GENDER:
        // Only Kliff has the choice: the female animations are what break his
        // crow wings and two-handed swords.
        for (int i = 0; i < (g_char == CHAR_KLIFF ? 3 : 2); ++i)
            items->push_back({ GENDERS[i], UiIcon(i == 0 ? "gender0" : "gender1"), i });
        *selected = g_gender == GENDER_FEMALE && !IdentityFemaleMoves(g_char) ? GENDER_CHOICE_FEMALE_MALE_MOVES : g_gender;
        break;

    case PAGE_RACE:
        for (int i = 0; i < 4; ++i)
        {
            char key[16];
            sprintf_s(key, "race%d%d", g_gender == GENDER_FEMALE ? 1 : 0, i);
            items->push_back({ RACES[i], UiIcon(key), i });
        }

        *selected = g_race;
        break;

    case PAGE_MESH:
    {
        uint32_t loaded = GameMeshOptionCount(g_char, page.target);

        if (page.target == MESH_BEARD)
        {
            items->push_back({ L"None", UiIcon("none"), NoneOption(g_char, MESH_BEARD) });

            if (IsNone(g_char, MESH_BEARD, g_view.mesh[page.target]))
                *selected = 0;
        }

        // Face details: slot 5 shows another head mixed into the chosen one,
        // or ("Same as head") follows the head.
        bool details = page.target == MESH_WHISKERS;

        if (details)
        {
            items->push_back({ L"Same as head", UiIcon("none"), -1 });

            if (ProfileDetails(g_char) < 0)
                *selected = 0;
        }

        size_t fixedItems = items->size();

        for (int pass = 0; pass < 2 && items->size() == fixedItems; ++pass)
        {
            for (const MeshOption& m : g_data.meshes)
            {
                if (m.slot != page.target || !m.shown || (loaded && (uint32_t)m.index[g_char] >= loaded))
                    continue;

                if (pass == 0 && !OptionFits(m))
                    continue;   // second pass shows everything if nothing fits

                swprintf_s(label, L"%s %d", ItemWord(TABS[g_tab], page), (int)(items->size() - fixedItems) + 1);
                items->push_back({ label, m.icon, m.index[g_char] });

                if (m.index[g_char] == g_view.mesh[page.target] && (!details || ProfileDetails(g_char) >= 0))
                    *selected = (int)items->size() - 1;
            }
        }
        break;
    }

    case PAGE_COLOR:
    {
        const DecorationParam& p = g_data.params[page.target];
        int palette = PaletteOf(page.target);

        if (palette < 0 || palette > 255)
            break;

        const std::vector<PaletteColor>& colors = g_data.palettes[palette];
        int count = (int)colors.size();

        if (p.known && p.max + 1 < count)
            count = p.max + 1;

        for (int i = 0; i < count; ++i)
        {
            Item it = { colors[i].name, L"", i, true, colors[i].r, colors[i].g, colors[i].b };
            items->push_back(it);
        }

        *selected = g_view.decoration[page.target];
        break;
    }

    case PAGE_TYPE:
    {
        const DecorationParam& p = g_data.params[page.target];
        int palette = PaletteOf(page.target);
        int count = palette >= 0 && palette < 256 ? g_data.textureCounts[palette] : 0;

        if (count <= 0)
            count = p.known ? p.max + 1 : 1;

        for (int i = 0; i < count; ++i)
        {
            if (i == 0)
                wcscpy_s(label, L"None");
            else
                swprintf_s(label, L"%s %d", page.itemWord, i);

            bool haveIcons = palette >= 0 && palette < 256 && i < (int)g_data.textureIcons[palette].size();
            std::wstring icon = haveIcons ? g_data.textureIcons[palette][i] : L"";
            items->push_back({ label, i == 0 && icon.empty() ? UiIcon("none") : icon, i });
        }

        *selected = g_view.decoration[page.target];
        break;
    }

    case PAGE_PRESET_LOAD:
    case PAGE_PRESET_SAVE:
        SeePresetSlots();
        items->push_back({ L"None", UiIcon("none"), 0 });

        for (int slot = 1; slot <= PRESET_SLOTS; ++slot)
        {
            swprintf_s(label, g_presetFilled[slot] ? L"Slot %d" : L"Slot %d (empty)", slot);
            items->push_back({ label, L"", slot });
        }

        *selected = page.kind == PAGE_PRESET_LOAD ? g_presetLoad : g_presetSave;
        break;

    case PAGE_EYES:
        for (int i = 0; i < EYE_COLOUR_COUNT; ++i)
        {
            const EyeColour& c = EYE_COLOURS[i];
            items->push_back({ c.name, L"", i, true, c.r, c.g, c.b });
        }

        *selected = EyesChosen(g_char);
        break;

    case PAGE_SLIDERS:
        break;
    }

    if (*selected >= (int)items->size())
        *selected = -1;
}

// ---------------------------------------------------------------------------
// Changing values (live preview)
// ---------------------------------------------------------------------------

static void SetMesh(int slot, int option)
{
    g_view.mesh[slot] = (uint8_t)option;
    g_touched.mesh[slot] = true;
    GameSetMesh(g_char, slot, (uint8_t)option);
}

static int FindOption(int ch, int slot, const std::string& mesh);

// The slot 5 option showing the same head as head option `head`, or -1.
static int HeadInSlot5(int ch, int head)
{
    for (const MeshOption& h : g_data.meshes)
        if (h.slot == MESH_HEAD && h.index[ch] == head)
            return FindOption(ch, MESH_WHISKERS, h.mesh);

    return -1;
}

int MenuHeadDetails(int ch, int head)
{
    return HeadInSlot5(ch, head);
}

static void SetValue(int index, int value)
{
    const DecorationParam& p = g_data.params[index];

    if (p.known)
    {
        if (value < p.min) value = p.min;
        if (value > p.max) value = p.max;
    }

    bool changed = g_view.decoration[index] != (uint8_t)value;
    g_view.decoration[index] = (uint8_t)value;
    g_touched.decoration[index] = true;
    GameSetDecoration(g_char, index, (uint8_t)value);

    if (changed && index >= MAKEUP_FIRST && index <= MAKEUP_LAST)
        GameRequestRebuild(g_char);
}

// The opacity value of a scar, tattoo or paint type, or -1.
static int OpacityOf(int type)
{
    static const int PAIRS[][2] = { { 13, 19 }, { 132, 138 }, { 63, 69 }, { 114, 120 }, { 72, 78 }, { 123, 129 } };

    for (const auto& p : PAIRS)
        if (p[0] == type)
            return p[1];

    return -1;
}

static void Choose(const Page& page, const Item& item)
{
    switch (page.kind)
    {
    case PAGE_GENDER:
    case PAGE_RACE:
        // A new skeleton, animations and base body: applied on the next load.
        if (page.kind == PAGE_GENDER)
        {
            g_gender = item.value == GENDER_CHOICE_FEMALE_MALE_MOVES ? GENDER_FEMALE : item.value;
            IdentityChooseFemaleMoves(g_char, item.value != GENDER_CHOICE_FEMALE_MALE_MOVES);
        }
        else
            g_race = item.value;

        IdentityChoose(g_char, g_gender, g_race);
        break;

    case PAGE_MESH:
        if (page.target == MESH_WHISKERS)
        {
            // Face details: the chosen head, or slot 5 back to the head's own.
            ProfileSetDetails(g_char, item.value);
            int option = item.value >= 0 ? item.value : HeadInSlot5(g_char, g_view.mesh[MESH_HEAD]);

            if (option >= 0)
                SetMesh(MESH_WHISKERS, option);

            break;
        }

        // A sculpt belongs to the head it was made on.
        if (page.target == MESH_HEAD && g_view.mesh[MESH_HEAD] != (uint8_t)item.value)
            FaceResetAll(g_char);

        SetMesh(page.target, item.value);
        break;

    case PAGE_COLOR:
    case PAGE_TYPE:
    {
        // "None" alone could leave a paint or tattoo on (one still loading
        // when it was chosen): its opacity goes to 0 as well, and back to full
        // when one is chosen again.
        int opacity = OpacityOf(page.target);

        if (opacity >= 0 && item.value == 0)
            SetValue(opacity, 0);
        else if (opacity >= 0 && g_view.decoration[opacity] == 0)
            SetValue(opacity, g_data.params[opacity].known ? g_data.params[opacity].max : 100);

        SetValue(page.target, item.value);
        break;
    }

    case PAGE_EYES:
        // The colour is swapped in while the eye files are read, so the head
        // is rebuilt through one with other eyes.
        if (EyesChosen(g_char) != item.value)
        {
            EyesChoose(g_char, item.value);
            ReloadHead();
        }
        break;

    case PAGE_PRESET_LOAD:
        g_presetLoad = item.value;
        g_presetLoadAt = GetTickCount();
        break;

    case PAGE_PRESET_SAVE:
        g_presetSave = item.value;
        break;

    case PAGE_SLIDERS:
        break;
    }
}

// ---------------------------------------------------------------------------
// Presets (presets.h)
// ---------------------------------------------------------------------------

// The editor's look as a preset keeps it: the plugin's own values in the
// Barber edition's rows (game.h), so a slot is the same in both editions.
static void PresetLookOf(Appearance* look)
{
    *look = g_view;

    for (int i = BARBER_SHAPE_ROW; i < DECORATION_COUNT; ++i)
        look->decoration[i] = 0;

    for (int i = 0; i < FaceSliderCount() && i < BARBER_FACE_ROWS; ++i)
        look->decoration[BARBER_SHAPE_ROW + i] = BarberShapeRow(FaceValue(g_char, i));

    for (int i = 0; i < BodySliderCount() && i < BARBER_BODY_ROWS + BARBER_BODY_MORE_ROWS; ++i)
        look->decoration[BarberBodyRow(i)] = BarberShapeRow(BodyValue(g_char, i));

    int eyes = EyesChosen(g_char), details = ProfileDetails(g_char);
    look->decoration[BARBER_EYE_ROW] = (uint8_t)(eyes >= 0 && eyes < EYE_COLOUR_COUNT ? eyes : 255);
    look->decoration[BARBER_HEIGHT_ROW] = BarberSizeRow(IdentityHeight(g_char));
    look->decoration[BARBER_HEAD_SIZE_ROW] = BarberSizeRow(IdentityHeadSize(g_char));
    look->decoration[BARBER_UNDERWEAR_ROW] = IdentityHideUnderwear(g_char) ? 1 : 0;
    look->decoration[BARBER_DETAILS_ROW] = (uint8_t)(details >= 0 ? details + 1 : 0);
    look->decoration[BARBER_DETAILS_HEAD_ROW] = (uint8_t)(details >= 0 ? g_view.mesh[MESH_HEAD] + 1 : 0);
}

// A whole look on the editor's character, as its pages put each part on (Esc
// takes it back with the rest).
static void PutLook(const Appearance& look, const AppearanceMask& mask)
{
    static const int SLOTS[] = { MESH_BODY, MESH_HEAD, MESH_HAIR, MESH_BEARD, MESH_WHISKERS };

    for (int slot : SLOTS)
    {
        int option = look.mesh[slot];

        // "None" in the beard slot is the lists' empty part; slot 5 follows the head.
        if (option == MESH_NONE && slot == MESH_BEARD)
            option = NoneOption(g_char, MESH_BEARD);
        else if (option == MESH_NONE && slot == MESH_WHISKERS)
            option = HeadInSlot5(g_char, g_view.mesh[MESH_HEAD]);

        if (mask.mesh[slot] && option >= 0 && option != MESH_NONE && option != g_view.mesh[slot])
            SetMesh(slot, option);
    }

    for (int i = 0; i < BARBER_SHAPE_ROW; ++i)
        if (mask.decoration[i] && look.decoration[i] != g_view.decoration[i])
            SetValue(i, look.decoration[i]);

    // Shape rows of a look from before them (game.h) stay as they are.
    bool unset = GameBarberShapesUnset(look);
    int laterZero = 0;

    for (int i = 0; i < BARBER_BODY_MORE_ROWS; ++i)
        laterZero += look.decoration[BARBER_BODY_MORE_ROW + i] == 0;

    for (int i = 0; !unset && i < FaceSliderCount() && i < BARBER_FACE_ROWS; ++i)
    {
        int row = BARBER_SHAPE_ROW + i, shape = BarberRowShape(look.decoration[row]);

        if (mask.decoration[row] && shape != FaceValue(g_char, i))
            FaceSetValue(g_char, i, shape);
    }

    for (int i = 0; i < BodySliderCount() && i < BARBER_BODY_ROWS + BARBER_BODY_MORE_ROWS; ++i)
    {
        int row = BarberBodyRow(i), shape = BarberRowShape(look.decoration[row]);

        if (mask.decoration[row] && !(i < BARBER_BODY_ROWS ? unset : laterZero == BARBER_BODY_MORE_ROWS) && shape != BodyValue(g_char, i))
            BodySetValue(g_char, i, shape);
    }

    if (mask.decoration[BARBER_HEIGHT_ROW] && look.decoration[BARBER_HEIGHT_ROW])
    {
        int height = BarberRowSize(look.decoration[BARBER_HEIGHT_ROW]);
        IdentityChooseHeight(g_char, height < HEIGHT_MIN ? HEIGHT_MIN : height > HEIGHT_MAX ? HEIGHT_MAX : height);
    }

    if (mask.decoration[BARBER_HEAD_SIZE_ROW] && look.decoration[BARBER_HEAD_SIZE_ROW])
    {
        int size = BarberRowSize(look.decoration[BARBER_HEAD_SIZE_ROW]);
        IdentityChooseHeadSize(g_char, size < HEAD_SIZE_MIN ? HEAD_SIZE_MIN : size > HEAD_SIZE_MAX ? HEAD_SIZE_MAX : size);
    }

    if (mask.decoration[BARBER_UNDERWEAR_ROW])
        IdentityChooseHideUnderwear(g_char, look.decoration[BARBER_UNDERWEAR_ROW] == 1);

    if (mask.decoration[BARBER_DETAILS_ROW])
        ProfileSetDetails(g_char, look.decoration[BARBER_DETAILS_ROW] - 1);

    // Last: the head is reloaded as it is now.
    int eyes = look.decoration[BARBER_EYE_ROW];

    if (mask.decoration[BARBER_EYE_ROW] && eyes < EYE_COLOUR_COUNT && eyes != EyesChosen(g_char))
    {
        EyesChoose(g_char, eyes);
        ReloadHead();
    }
}

// A slot's look on, or (none, an empty slot) the look from before the first.
static void LoadPreset(int slot)
{
    Appearance look;
    AppearanceMask mask;

    if (slot >= 1 && PresetLoad(g_char, slot, &look, &mask))
    {
        if (!g_presetPut)
            PresetLookOf(&g_presetBefore);

        g_presetPut = true;
        PutLook(look, mask);
    }
    else if (g_presetPut)
    {
        PresetParts(&mask);
        PutLook(g_presetBefore, mask);
        g_presetPut = false;
        Log("presets: %S's look from before the presets back", CHARACTER_NAMES[g_char]);
    }

    g_presetLoaded = slot;
}

// ---------------------------------------------------------------------------
// Open / close
// ---------------------------------------------------------------------------

void MenuInit(const char* folder)
{
    strcpy_s(g_folder, folder);
    g_dataLoaded = MenuDataLoad(folder, &g_data);
    ProfileSetConversion(&g_data);
    IdentityInit(folder, &g_data);
    EyesInit(folder);
    GameSetMarker(g_data.markerSlot, (uint32_t)g_data.markerCount);
    GameSetHeadChooser(ChooseAwayHead);

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        if (g_data.startKnown[ch])
            GameSetStartValues(ch, g_data.start[ch]);

    if (g_data.markerSlot < 0)
        Log("menu data has no character marker - rebuild it with tools/build_data.py");
}

static void Open(int ch)
{
    g_char = ch;
    GameRequestValues(ch);
    g_restartNotice.clear();
    OverlaySetDrawing(false);
    GameGetDesired(g_char, &g_openDesired, &g_openMask);

    // A character the game does not have right now shows their saved look.
    g_openPartsKnown = GameReadAppearance(g_char, &g_openActual);
    g_openValuesKnown = g_openPartsKnown && GameCharacterHasValues(g_char);

    if (!g_openPartsKnown)
        g_openActual = g_openDesired;

    // Show the game's current look, with chosen values that may still be on
    // their way in on top.
    g_view = g_openActual;

    for (int i = 0; i < DECORATION_COUNT; ++i)
        if (g_openMask.decoration[i])
            g_view.decoration[i] = g_openDesired.decoration[i];

    for (int i = 0; i < MESH_SLOT_COUNT; ++i)
        if (g_openMask.mesh[i])
            g_view.mesh[i] = g_openDesired.mesh[i];

    g_touched = {};
    IdentityChosen(g_char, &g_gender, &g_race);
    g_openGender = g_gender;
    g_openRace = g_race;
    g_openEyes = EyesChosen(g_char);
    g_openHeight = IdentityHeight(g_char);
    g_openHeadSize = IdentityHeadSize(g_char);
    g_openHideUnderwear = IdentityHideUnderwear(g_char);
    g_openFemaleMoves = IdentityFemaleMoves(g_char);
    g_openDetails = ProfileDetails(g_char);

    for (int i = 0; i < FaceSliderCount() && i < FACE_OPEN_MAX; ++i)
        g_openFace[i] = FaceValue(g_char, i);

    for (int i = 0; i < BodySliderCount() && i < FACE_OPEN_MAX; ++i)
        g_openBody[i] = BodyValue(g_char, i);

    g_presetLoad = g_presetLoaded = g_presetSave = 0;
    g_presetPut = false;
    g_presetFilledAt = 0;
    g_armorStep = 0;
    ArmorSetStep(g_char, 0);

    g_scrollRow = 0;
    g_sliderRow = 0;
}

// Gender, race and height are built in when the game starts: tells which of
// them differ from what the character was built with.
static std::wstring RestartNeeded(int ch)
{
    int gender, race, builtGender, builtRace;
    IdentityChosen(ch, &gender, &race);

    if (!IdentityLoaded(ch, &builtGender, &builtRace))
        IdentityNative(ch, &builtGender, &builtRace);

    std::wstring what;

    if (gender != builtGender)
        what += L"gender";

    if (race != builtRace)
        what += std::wstring(what.empty() ? L"" : L", ") + L"race";

    if (gender == GENDER_FEMALE && IdentityFemaleMoves(ch) != IdentityStartFemaleMoves(ch))
        what += std::wstring(what.empty() ? L"" : L", ") + L"animations";

    if (IdentityHeight(ch) != IdentityLoadedHeight(ch))
        what += std::wstring(what.empty() ? L"" : L", ") + L"height";

    if (IdentityHeadSize(ch) != IdentityLoadedHeadSize(ch))
        what += std::wstring(what.empty() ? L"" : L", ") + L"head size";

    return what;
}

static void Keep()
{
    // A Load slot chosen a moment ago is kept too.
    if (g_presetLoad != g_presetLoaded)
        LoadPreset(g_presetLoad);

    if (g_presetSave)
    {
        Appearance look;
        PresetLookOf(&look);
        PresetSave(g_char, g_presetSave, look);
        g_presetSave = 0;
    }

    OverlaySetVisible(false);
    CameraMenuClosed();
    ArmorSetStep(g_char, 0);
    ProfileSaveIfChanged();
    Log("menu: %S changes kept", CHARACTER_NAMES[g_char]);

    // Not over the unsupported notice, which would then stay drawn.
    std::wstring what = g_unsupported ? std::wstring() : RestartNeeded(g_char);

    if (!what.empty())
    {
        g_restartNotice = std::wstring(CHARACTER_NAMES[g_char]) + L"'s " + what +
            L" will be fully applied after restarting the game.";
        g_restartNoticeAt = GetTickCount();
        OverlaySetDrawing(true);
        Log("menu: restart notice shown (%S)", what.c_str());
    }
}

static void Cancel()
{
    Appearance values = g_openDesired;
    AppearanceMask mask = g_openMask;

    // Values first changed in this session go back to what the game had. For a
    // character the game did not have then (or gave no values yet) they are
    // left out, as they were: what it had is not known (it was 0 for them all).
    for (int i = 0; i < DECORATION_COUNT; ++i)
    {
        if (g_touched.decoration[i] && !mask.decoration[i] && g_openValuesKnown)
        {
            values.decoration[i] = g_openActual.decoration[i];
            mask.decoration[i] = true;
        }
    }

    for (int i = 0; i < MESH_SLOT_COUNT; ++i)
    {
        if (g_touched.mesh[i] && !mask.mesh[i] && g_openPartsKnown)
        {
            values.mesh[i] = g_openActual.mesh[i];
            mask.mesh[i] = true;
        }
    }

    GameSetDesired(g_char, values, mask);
    g_gender = g_openGender;
    g_race = g_openRace;
    IdentityChoose(g_char, g_gender, g_race);
    IdentityChooseHeight(g_char, g_openHeight);
    IdentityChooseHeadSize(g_char, g_openHeadSize);

    IdentityChooseHideUnderwear(g_char, g_openHideUnderwear);
    IdentityChooseFemaleMoves(g_char, g_openFemaleMoves);
    ProfileSetDetails(g_char, g_openDetails);

    for (int i = 0; i < FaceSliderCount() && i < FACE_OPEN_MAX; ++i)
        if (FaceValue(g_char, i) != g_openFace[i])
            FaceSetValue(g_char, i, g_openFace[i]);

    for (int i = 0; i < BodySliderCount() && i < FACE_OPEN_MAX; ++i)
        if (BodyValue(g_char, i) != g_openBody[i])
            BodySetValue(g_char, i, g_openBody[i]);

    bool makeupTouched = false;

    for (int i = MAKEUP_FIRST; i <= MAKEUP_LAST; ++i)
        makeupTouched = makeupTouched || g_touched.decoration[i];

    bool eyesTouched = EyesChosen(g_char) != g_openEyes;

    if (eyesTouched)
        EyesChoose(g_char, g_openEyes);

    if (eyesTouched)
        ReloadHead();
    else if (makeupTouched)
        GameRequestRebuild(g_char);

    // Nothing of the Presets pages is acted on.
    g_presetLoad = g_presetLoaded;
    g_presetSave = 0;

    OverlaySetVisible(false);
    CameraMenuClosed();
    ArmorSetStep(g_char, 0);
    Log("menu: %S changes cancelled", CHARACTER_NAMES[g_char]);
}

void MenuCloseKeeping()
{
    AcquireSRWLockExclusive(&g_lock);

    if (OverlayVisible())
        Keep();

    ReleaseSRWLockExclusive(&g_lock);
}

void MenuToggle(int ch)
{
    if (ch < 0 || ch >= CHARACTER_COUNT)
        return;

    AcquireSRWLockExclusive(&g_lock);

    bool open = OverlayVisible();

    if (open)
        Keep();

    // The same key closes the editor; another character's key switches to them.
    if ((!open || ch != g_char) && g_dataLoaded)
    {
        Open(ch);
        OverlaySetVisible(true);
        CameraMenuOpened(ch);
        Log("menu opened for %S", CHARACTER_NAMES[ch]);
        GameLogCharacter(ch);
    }

    ReleaseSRWLockExclusive(&g_lock);
}

// ---------------------------------------------------------------------------
// Keeping body, head and hair matched to the loaded race and gender
// ---------------------------------------------------------------------------

// The save (or the profile) can hold a body, head or hair made for another
// skeleton, which then looks stretched. Such a choice is replaced by the race
// and gender's base one (the values of its base character file).

static int FindOption(int ch, int slot, const std::string& mesh)
{
    for (const MeshOption& m : g_data.meshes)
        if (m.slot == slot && m.mesh == mesh)
            return m.index[ch];

    return -1;
}

std::string MenuMeshName(int ch, int slot, int option)
{
    for (const MeshOption& m : g_data.meshes)
        if (ch >= 0 && ch < CHARACTER_COUNT && m.slot == slot && m.index[ch] == option)
            return m.mesh;

    return std::string();
}

int MenuMeshOption(int ch, int slot, const std::string& mesh)
{
    return ch >= 0 && ch < CHARACTER_COUNT ? FindOption(ch, slot, mesh) : -1;
}

static int FirstFitting(int ch, int slot, int gender, int race)
{
    uint32_t loaded = GameMeshOptionCount(ch, slot);

    for (const MeshOption& m : g_data.meshes)
        if (m.slot == slot && m.shown && OptionFitsFor(m, gender, race) && (!loaded || (uint32_t)m.index[ch] < loaded))
            return m.index[ch];

    return -1;
}

// A head changed before the game built the character (MenuFitBeforeBuild): the Face
// Shape of the head before it is reset here, on the plugin's own thread.
static volatile LONG g_headFittedBeforeBuild[CHARACTER_COUNT];

unsigned MenuFitBeforeBuild(int ch, Appearance* look, const uint32_t* counts)
{
    int gender, race;

    if (!g_dataLoaded || ch < 0 || ch >= CHARACTER_COUNT || !IdentityLoaded(ch, &gender, &race))
        return 0;

    // As FitCharacter: what the player chose counts, not what the save holds.
    Appearance desired;
    AppearanceMask mask;
    GameGetDesired(ch, &desired, &mask);
    Appearance view = *look;

    for (int s = 0; s < MESH_SLOT_COUNT; ++s)
        if (mask.mesh[s])
            view.mesh[s] = desired.mesh[s];

    int nativeGender, nativeRace;
    IdentityNative(ch, &nativeGender, &nativeRace);
    bool themselves = gender == nativeGender && race == nativeRace && g_data.own[ch].known;
    const BaseCharacter& base = themselves ? g_data.own[ch] : g_data.bases[gender][race];
    static const std::string none;
    const std::string* baseMesh[5] = { &base.body, &base.head, &base.hair, &none, &base.head };
    const int slots[5] = { MESH_BODY, MESH_HEAD, MESH_HAIR, MESH_BEARD, MESH_WHISKERS };
    unsigned changed = 0;

    // An option the loaded list has, put into the look.
    auto set = [&](int slot, int option)
    {
        if (option < 0 || option == MESH_NONE || (uint32_t)option >= counts[slot] || option == look->mesh[slot])
            return;

        look->mesh[slot] = (uint8_t)option;
        view.mesh[slot] = (uint8_t)option;
        changed |= 1u << slot;
    };

    auto optionOf = [&](int slot, int value) -> const MeshOption*
    {
        const MeshOption* found = NULL;

        for (const MeshOption& m : g_data.meshes)
            if (m.slot == slot && m.index[ch] == value)
                found = &m;

        return found;
    };

    for (int i = 0; i < 5; ++i)
    {
        int slot = slots[i];
        const MeshOption* current = optionOf(slot, view.mesh[slot]);

        if (slot == MESH_WHISKERS)
        {
            // Slot 5 holds heads; it follows the head. Left alone when it holds a head
            // of the character's gender (the head's own, or Face Details); filled when
            // empty, and put right when it holds a head of the other gender.
            if (view.mesh[MESH_WHISKERS] != MESH_NONE && current && OptionFitsFor(*current, gender, race))
                continue;

            int wanted = -1;

#if CC_BARBER
            int kept = look->decoration[BARBER_DETAILS_ROW] - 1, keptHead = look->decoration[BARBER_DETAILS_HEAD_ROW] - 1;
            const MeshOption* keptOption = kept >= 0 && keptHead == view.mesh[MESH_HEAD] ? optionOf(MESH_WHISKERS, kept) : NULL;

            if (keptOption && OptionFitsFor(*keptOption, gender, race))
                wanted = kept;
#else
            int details = ProfileDetails(ch);
            const MeshOption* detailsOption = details >= 0 ? optionOf(MESH_WHISKERS, details) : NULL;

            if (detailsOption && OptionFitsFor(*detailsOption, gender, race))
                wanted = details;
#endif

            if (wanted < 0)
                wanted = HeadInSlot5(ch, view.mesh[MESH_HEAD]);

            set(MESH_WHISKERS, wanted);
            continue;
        }

        // A woman's beard slot at "none" shows option 0, a beard.
        if (slot == MESH_BEARD && gender == GENDER_FEMALE && view.mesh[MESH_BEARD] == MESH_NONE)
        {
            set(MESH_BEARD, NoneOption(ch, MESH_BEARD));
            continue;
        }

        if (!current || current->mesh == "-" || current->mesh == NO_BEARD_MESH || current->mesh == NO_BEARD_MESH_OLD)
            continue;

        // Women start without a beard: one from the save is removed, one chosen stays.
        bool unwantedBeard = slot == MESH_BEARD && gender == GENDER_FEMALE && !mask.mesh[MESH_BEARD];

        if (OptionFitsFor(*current, gender, race) && !unwantedBeard)
        {
            // The player's choice, not in the list yet: put in with the rest (not into a
            // slot the save left empty: the game fills that one from the character's file).
            if (mask.mesh[slot] && slot != MESH_BEARD && look->mesh[slot] != MESH_NONE)
                set(slot, view.mesh[slot]);

            continue;
        }

        int replacement = slot == MESH_BEARD ? NoneOption(ch, MESH_BEARD) : FindOption(ch, slot, *baseMesh[i]);

        if (replacement < 0 || (uint32_t)replacement >= counts[slot])
        {
            replacement = -1;

            for (const MeshOption& m : g_data.meshes)
                if (m.slot == slot && m.shown && OptionFitsFor(m, gender, race) && (uint32_t)m.index[ch] < counts[slot])
                {
                    replacement = m.index[ch];
                    break;
                }
        }

        bool head = slot == MESH_HEAD && replacement >= 0 && replacement != look->mesh[slot];
        set(slot, replacement);

        if (head && (changed & (1u << MESH_HEAD)))
            InterlockedExchange(&g_headFittedBeforeBuild[ch], 1);
    }

    return changed;
}

static void FitCharacter(int ch)
{
    int gender, race;
    Appearance look;

    // A head fitted before the game built the character: its Face Shape starts anew, as
    // when the head is replaced below.
    if (InterlockedExchange(&g_headFittedBeforeBuild[ch], 0))
        FaceResetAll(ch);

    if (!IdentityLoaded(ch, &gender, &race) || GameHeadRebuilding(ch) || !GameReadAppearance(ch, &look))
        return;

    Appearance desired;
    AppearanceMask desiredMask;
    GameGetDesired(ch, &desired, &desiredMask);

    // The player's choices are checked, not what the save loads before they
    // are applied: a loaded look replaced here would overwrite the profile.
    for (int s = 0; s < MESH_SLOT_COUNT; ++s)
        if (desiredMask.mesh[s])
            look.mesh[s] = desired.mesh[s];

    // As themselves, characters go back to their own body, head and hair;
    // as another race, to that race's base ones.
    int nativeGender, nativeRace;
    IdentityNative(ch, &nativeGender, &nativeRace);
    bool themselves = gender == nativeGender && race == nativeRace && g_data.own[ch].known;
    const BaseCharacter& base = themselves ? g_data.own[ch] : g_data.bases[gender][race];

    // Slot 5 holds heads too in the mod's lists; it follows the head.
    static const std::string none;
    const std::string* baseMesh[5] = { &base.body, &base.head, &base.hair, &none, &base.head };
    const int slots[5] = { MESH_BODY, MESH_HEAD, MESH_HAIR, MESH_BEARD, MESH_WHISKERS };

    for (int i = 0; i < 5; ++i)
    {
        int slot = slots[i];
        const MeshOption* current = NULL;

        for (const MeshOption& m : g_data.meshes)
            if (m.slot == slot && m.index[ch] == look.mesh[slot])
                current = &m;

        // Slot 5 follows the head: "none" there shows option 0 (Kliff's head).
        // Face details chosen in the editor (another head of the gender,
        // mixed into the chosen one) stay; one that no longer fits the
        // character's gender goes back to following the head.
        if (slot == MESH_WHISKERS)
        {
            int wanted = -1, details = ProfileDetails(ch);

#if CC_BARBER
            // The barber sets slot 5 with the head, then Face Details may change
            // it. The game hands it back empty after a load: Face Details kept in
            // the save's rows (game.h) for this head, and fitting the gender, go
            // back; otherwise only an empty slot is filled (the head's own).
            int kept = look.decoration[BARBER_DETAILS_ROW] - 1, keptHead = look.decoration[BARBER_DETAILS_HEAD_ROW] - 1;
            bool keep = false;

            // What the character has, each time it changes (Face Details reports).
            static int s_seen[CHARACTER_COUNT][3] = { { -2, -2, -2 }, { -2, -2, -2 }, { -2, -2, -2 } };
            int seen[3] = { look.mesh[MESH_HEAD], look.mesh[MESH_WHISKERS], kept * 1000 + keptHead };

            if (memcmp(seen, s_seen[ch], sizeof(seen)) != 0)
            {
                memcpy(s_seen[ch], seen, sizeof(seen));
                Log("menu: %S's face details %d on head %d (kept in the save: %d on head %d)", CHARACTER_NAMES[ch], look.mesh[MESH_WHISKERS],
                    look.mesh[MESH_HEAD], kept, keptHead);
            }

            if (kept >= 0 && keptHead == look.mesh[MESH_HEAD])
                for (const MeshOption& d : g_data.meshes)
                    keep = keep || (d.slot == MESH_WHISKERS && d.index[ch] == kept && OptionFitsFor(d, gender, race));

            if (keep)
            {
                if (look.mesh[MESH_WHISKERS] != kept && !(desiredMask.mesh[MESH_WHISKERS] && desired.mesh[MESH_WHISKERS] == kept))
                {
                    Log("menu: %S's face details (%d) back from the save", CHARACTER_NAMES[ch], kept);
                    GameSetMesh(ch, MESH_WHISKERS, (uint8_t)kept);
                }

                continue;
            }

            // A filled slot stays, unless it holds a head of the other gender: the
            // details of the head worn before a gender change (a man's features on
            // a woman's head). That one goes back to the head's own.
            if (look.mesh[MESH_WHISKERS] != MESH_NONE)
            {
                bool fits = true;

                for (const MeshOption& d : g_data.meshes)
                    if (d.slot == MESH_WHISKERS && d.index[ch] == look.mesh[MESH_WHISKERS])
                        fits = OptionFitsFor(d, gender, race);

                if (fits)
                    continue;
            }
#endif

            if (details >= 0)
            {
                for (const MeshOption& d : g_data.meshes)
                    if (d.slot == MESH_WHISKERS && d.index[ch] == details && OptionFitsFor(d, gender, race))
                        wanted = details;

                if (wanted < 0)
                {
                    Log("menu: %S's face details (%d) do not fit a %s - back to the head's own", CHARACTER_NAMES[ch], details,
                        gender == GENDER_FEMALE ? "woman" : "man");
                    ProfileSetDetails(ch, -1);
                }
            }

            if (wanted < 0)
                wanted = HeadInSlot5(ch, look.mesh[MESH_HEAD]);

            // Set once: until the character is built it stays pending.
            bool pending = desiredMask.mesh[MESH_WHISKERS] && desired.mesh[MESH_WHISKERS] == wanted;

            if (wanted >= 0 && wanted != look.mesh[MESH_WHISKERS] && !pending)
            {
                Log("menu: %S's slot 5 set to %s (%d)", CHARACTER_NAMES[ch], details >= 0 ? "the face details" : "match the head", wanted);
                GameSetMesh(ch, MESH_WHISKERS, (uint8_t)wanted);
            }

            continue;
        }

        // A woman's beard slot at "none" shows option 0, a beard.
        if (slot == MESH_BEARD && gender == GENDER_FEMALE && look.mesh[MESH_BEARD] == MESH_NONE &&
            !(desiredMask.mesh[MESH_BEARD] && desired.mesh[MESH_BEARD] == MESH_NONE && NoneOption(ch, MESH_BEARD) == MESH_NONE))
        {
            int none = NoneOption(ch, MESH_BEARD);
            bool pending = desiredMask.mesh[MESH_BEARD] && desired.mesh[MESH_BEARD] == none;

            if (none != MESH_NONE && !pending)
            {
                Log("menu: %S's beard set to none (%d)", CHARACTER_NAMES[ch], none);
                GameSetMesh(ch, MESH_BEARD, (uint8_t)none);
            }

            continue;
        }

        if (!current || current->mesh == "-" || current->mesh == NO_BEARD_MESH || current->mesh == NO_BEARD_MESH_OLD)
            continue;

        // Women start without a beard: one from the save is removed, one
        // chosen in the Beard tab stays.
        bool unwantedBeard = slot == MESH_BEARD && gender == GENDER_FEMALE &&
            !(desiredMask.mesh[MESH_BEARD] && desired.mesh[MESH_BEARD] == look.mesh[MESH_BEARD]);

        if (OptionFitsFor(*current, gender, race) && !unwantedBeard)
            continue;

        // A beard that does not fit is removed.
        int replacement = slot == MESH_BEARD ? NoneOption(ch, MESH_BEARD) : FindOption(ch, slot, *baseMesh[i]);

        if (replacement < 0)
            replacement = FirstFitting(ch, slot, gender, race);

        if (replacement >= 0 && !(desiredMask.mesh[slot] && desired.mesh[slot] == replacement))
        {
            static const char* const NAMES[] = { "body", "head", "hair", "beard", "slot 4", "slot 5" };
            Log("menu: %S's %s option %d does not fit, using %d", CHARACTER_NAMES[ch], NAMES[slot], look.mesh[slot], replacement);
            GameSetMesh(ch, slot, (uint8_t)replacement);

            // What follows in this pass (slot 5, the head's own face details) goes
            // by the new option: by the old head, a woman got the man's features.
            look.mesh[slot] = (uint8_t)replacement;

            if (slot == MESH_HEAD)
                FaceResetAll(ch);

            if (ch == g_char)
                g_view.mesh[slot] = (uint8_t)replacement;
        }
    }
}

void MenuPoll()
{
    static DWORD last = 0;
    DWORD now = GetTickCount();

    if (!g_dataLoaded)
        return;

    if (g_presetLoad != g_presetLoaded)
    {
        AcquireSRWLockExclusive(&g_lock);

        if (OverlayVisible() && g_presetLoad != g_presetLoaded && GetTickCount() - g_presetLoadAt >= PRESET_REST_MS)
            LoadPreset(g_presetLoad);

        ReleaseSRWLockExclusive(&g_lock);
    }

    if (now - last < 500)
        return;

    last = now;
    AcquireSRWLockExclusive(&g_lock);

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        FitCharacter(ch);

    ReleaseSRWLockExclusive(&g_lock);
}

// ---------------------------------------------------------------------------
// Keys
// ---------------------------------------------------------------------------

static void MoveSelection(int delta)
{
    const Page& page = CurrentPage();
    std::vector<Item> items;
    int selected;
    BuildItems(page, &items, &selected);

    if (items.empty())
        return;

    int next = selected < 0 ? 0 : selected + delta;

    if (next < 0) next = 0;
    if (next >= (int)items.size()) next = (int)items.size() - 1;

    if (next != selected)
        Choose(page, items[next]);
}

static void AdjustSlider(int delta)
{
    const Page& page = CurrentPage();

    if (g_sliderRow >= page.sliderCount)
        return;

    int index = page.sliders[g_sliderRow];

    if (index == SLIDER_HEIGHT)
    {
        int height = IdentityHeight(g_char) + delta;
        IdentityChooseHeight(g_char, height < HEIGHT_MIN ? HEIGHT_MIN : height > HEIGHT_MAX ? HEIGHT_MAX : height);
        return;
    }

    if (index == SLIDER_HEAD_SIZE)
    {
        int size = IdentityHeadSize(g_char) + delta;
        IdentityChooseHeadSize(g_char, size < HEAD_SIZE_MIN ? HEAD_SIZE_MIN : size > HEAD_SIZE_MAX ? HEAD_SIZE_MAX : size);
        return;
    }

    if (index == SLIDER_UNDERWEAR)
    {
        if (delta)
            IdentityChooseHideUnderwear(g_char, delta > 0);

        return;
    }

    if (IsBodySlider(index))
    {
        int slider = SLIDER_BODY - index;
        BodySetValue(g_char, slider, BodyValue(g_char, slider) + delta);
        return;
    }

    if (IsFaceSlider(index))
    {
        int slider = SLIDER_FACE - index;
        FaceSetValue(g_char, slider, FaceValue(g_char, slider) + delta);
        return;
    }

    SetValue(index, g_view.decoration[index] + delta);
}

// The character's look back to what they start with, in one go (Esc undoes it
// like any change). Gender and race stay: they rebuild the character. A man's
// beard stays too: the game's starting one is not in the package's lists.
static void ResetAll()
{
    int gender, race, nativeGender, nativeRace;
    BuiltAs(g_char, &gender, &race);
    IdentityNative(g_char, &nativeGender, &nativeRace);
    bool themselves = gender == nativeGender && race == nativeRace && g_data.own[g_char].known;
    const BaseCharacter& base = themselves ? g_data.own[g_char] : g_data.bases[gender][race];

    for (int i = 0; i < DECORATION_COUNT; ++i)
        if (g_view.decoration[i] != g_data.start[g_char][i])
            SetValue(i, g_data.start[g_char][i]);

    const std::pair<int, const std::string*> parts[] = { { MESH_HEAD, &base.head }, { MESH_HAIR, &base.hair }, { MESH_BODY, &base.body } };

    for (const auto& part : parts)
    {
        int option = FindOption(g_char, part.first, *part.second);

        if (option >= 0)
            SetMesh(part.first, option);
    }

    if (gender == GENDER_FEMALE)
    {
        int none = NoneOption(g_char, MESH_BEARD);

        if (none != MESH_NONE)
            SetMesh(MESH_BEARD, none);
    }

    ProfileSetDetails(g_char, -1);
    int details = HeadInSlot5(g_char, g_view.mesh[MESH_HEAD]);

    if (details >= 0)
        SetMesh(MESH_WHISKERS, details);

    FaceResetAll(g_char);

    for (int i = 0; i < BodySliderCount(); ++i)
        BodySetValue(g_char, i, 0);

    IdentityChooseHeight(g_char, 0);
    IdentityChooseHeadSize(g_char, 0);

    IdentityChooseHideUnderwear(g_char, false);

    if (EyesChosen(g_char) != 0)
    {
        EyesChoose(g_char, 0);
        ReloadHead();
    }

    Log("menu: %S's look reset to their start", CHARACTER_NAMES[g_char]);
}

void MenuKey(int vk)
{
    AcquireSRWLockExclusive(&g_lock);

    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const Page& page = CurrentPage();
    bool sliders = page.kind == PAGE_SLIDERS;

    // Over the unsupported notice the pages are not shown: nothing is chosen
    // (D on the Gender tab set Kliff female for the next start).
    if (g_unsupported && vk != VK_ESCAPE && vk != VK_RETURN && vk != VK_SPACE)
    {
        ReleaseSRWLockExclusive(&g_lock);
        return;
    }

    switch (vk)
    {
    case VK_ESCAPE:
        Cancel();
        break;

    case VK_RETURN:
    case VK_SPACE:
        Keep();
        break;

    case VK_TAB:
        g_tab = (g_tab + (shift ? TAB_COUNT - 1 : 1)) % TAB_COUNT;
        g_scrollRow = g_sliderRow = 0;
        break;

    case 'Q':
    case VK_OEM_4:      // [ (for keyboards where Q is elsewhere)
        g_page[g_tab] = (g_page[g_tab] + TABS[g_tab].pageCount - 1) % TABS[g_tab].pageCount;
        g_scrollRow = g_sliderRow = 0;
        break;

    case 'E':
    case VK_OEM_6:      // ]
        g_page[g_tab] = (g_page[g_tab] + 1) % TABS[g_tab].pageCount;
        g_scrollRow = g_sliderRow = 0;
        break;

    case VK_LEFT:
    case 'A':
        if (sliders) AdjustSlider(shift ? -10 : -1);
        else MoveSelection(-1);
        break;

    case VK_RIGHT:
    case 'D':
        if (sliders) AdjustSlider(shift ? 10 : 1);
        else MoveSelection(1);
        break;

    case VK_UP:
    case 'W':
        if (sliders) g_sliderRow = g_sliderRow > 0 ? g_sliderRow - 1 : 0;
        else MoveSelection(-GRID_COLUMNS);
        break;

    case VK_DOWN:
    case 'S':
        if (sliders) g_sliderRow = g_sliderRow + 1 < page.sliderCount ? g_sliderRow + 1 : g_sliderRow;
        else MoveSelection(GRID_COLUMNS);
        break;

    // The preview camera: face / body.
    case 'R':
        CameraToggleView();
        break;

    // The headgear off, all armor off, everything on (as the barber's G).
    case 'G':
        g_armorStep = (g_armorStep + 1) % 3;
        ArmorSetStep(g_char, g_armorStep);
        break;

    // A Face or Body Shape page's sliders back to 0; with Shift, the whole look.
    case 'X':
        if (shift)
        {
            ResetAll();
            break;
        }

        for (int i = 0; sliders && i < page.sliderCount; ++i)
        {
            int index = page.sliders[i];

            if (IsBodySlider(index))
                BodySetValue(g_char, SLIDER_BODY - index, 0);
            else if (IsFaceSlider(index))
                FaceSetValue(g_char, SLIDER_FACE - index, 0);
        }
        break;

    case VK_PRIOR:
        if (!sliders) MoveSelection(-GRID_COLUMNS * 3);
        break;

    case VK_NEXT:
        if (!sliders) MoveSelection(GRID_COLUMNS * 3);
        break;

    default:
        // 1..9 and 0 jump to the first ten tabs, as Tab does.
        if (vk >= '1' && vk <= '9' && vk - '1' < TAB_COUNT)
        {
            g_tab = vk - '1';
            g_scrollRow = g_sliderRow = 0;
        }
        else if (vk == '0' && TAB_COUNT >= 10)
        {
            g_tab = 9;
            g_scrollRow = g_sliderRow = 0;
        }
        break;
    }

    ReleaseSRWLockExclusive(&g_lock);
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

struct Style
{
    bool ready;
    IDWriteTextFormat* title;
    IDWriteTextFormat* body;
    IDWriteTextFormat* caption;
    IDWriteTextFormat* tab;
    IDWriteTextFormat* big;
    IDWriteTextFormat* note;    // caption size, wraps onto a second line
    ID2D1SolidColorBrush* gold;
    ID2D1SolidColorBrush* text;
    ID2D1SolidColorBrush* dim;
    ID2D1SolidColorBrush* line;
    ID2D1SolidColorBrush* tabOff;
    ID2D1SolidColorBrush* tabOn;
    ID2D1SolidColorBrush* cell;
    ID2D1SolidColorBrush* iconCell;     // opaque, the icons' own background (build_data.py ICON_BACKGROUND)
    ID2D1SolidColorBrush* swatch;
    ID2D1SolidColorBrush* barBack;
    ID2D1LinearGradientBrush* panel;
    float scale;
};

static Style g_style = {};
static std::unordered_map<std::wstring, ID2D1Bitmap*> g_icons;

static IDWriteTextFormat* Font(IDWriteFactory* write, float size, DWRITE_TEXT_ALIGNMENT align)
{
    IDWriteTextFormat* f = NULL;
    write->CreateTextFormat(L"Georgia", NULL, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);

    if (f)
    {
        f->SetTextAlignment(align);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }

    return f;
}

static void MakeStyle(const OverlayDrawContext& ctx)
{
    float s = ctx.height / 1080.0f;
    ID2D1DeviceContext* dc = ctx.dc;
    Style& st = g_style;

    st.scale = s;
    st.title = Font(ctx.write, 26 * s, DWRITE_TEXT_ALIGNMENT_CENTER);
    st.body = Font(ctx.write, 20 * s, DWRITE_TEXT_ALIGNMENT_LEADING);
    st.caption = Font(ctx.write, 17 * s, DWRITE_TEXT_ALIGNMENT_CENTER);
    st.tab = Font(ctx.write, 17 * s, DWRITE_TEXT_ALIGNMENT_CENTER);
    st.big = Font(ctx.write, 24 * s, DWRITE_TEXT_ALIGNMENT_CENTER);
    st.note = Font(ctx.write, 17 * s, DWRITE_TEXT_ALIGNMENT_CENTER);

    if (st.note)
        st.note->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);

    dc->CreateSolidColorBrush(D2D1::ColorF(0.93f, 0.76f, 0.45f), &st.gold);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.93f, 0.91f, 0.87f), &st.text);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.62f, 0.60f, 0.56f), &st.dim);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.55f, 0.47f, 0.32f, 0.8f), &st.line);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.16f, 0.13f, 0.09f, 0.85f), &st.tabOff);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.55f, 0.39f, 0.15f, 0.95f), &st.tabOn);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.11f, 0.10f, 0.09f, 0.75f), &st.cell);
    dc->CreateSolidColorBrush(D2D1::ColorF(24 / 255.0f, 22 / 255.0f, 20 / 255.0f, 1.0f), &st.iconCell);
    dc->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &st.swatch);
    dc->CreateSolidColorBrush(D2D1::ColorF(0.25f, 0.22f, 0.18f, 0.9f), &st.barBack);

    // Panel fades in from the left like the game's own side menus.
    D2D1_GRADIENT_STOP stops[] = {
        { 0.0f, D2D1::ColorF(0.06f, 0.055f, 0.05f, 0.0f) },
        { 0.12f, D2D1::ColorF(0.06f, 0.055f, 0.05f, 0.82f) },
        { 1.0f, D2D1::ColorF(0.06f, 0.055f, 0.05f, 0.9f) } };
    ID2D1GradientStopCollection* collection = NULL;
    dc->CreateGradientStopCollection(stops, 3, &collection);

    if (collection)
    {
        dc->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(1, 0)),
            collection, &st.panel);
        collection->Release();
    }

    st.ready = st.title && st.body && st.caption && st.tab && st.big && st.gold && st.text && st.dim &&
        st.line && st.tabOff && st.tabOn && st.cell && st.iconCell && st.swatch && st.barBack && st.panel;
}

static void Text(ID2D1DeviceContext* dc, const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, ID2D1Brush* b)
{
    dc->DrawTextW(s.c_str(), (UINT32)s.size(), f, r, b, D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

// Loads at most a few icons per frame so opening a big list does not stutter.
static ID2D1Bitmap* Icon(const std::wstring& path, int* budget)
{
    if (path.empty())
        return NULL;

    auto it = g_icons.find(path);

    if (it != g_icons.end())
        return it->second;

    if (*budget <= 0)
        return NULL;

    --*budget;
    ID2D1Bitmap* bitmap = OverlayLoadImage(path.c_str());
    g_icons[path] = bitmap;
    return bitmap;
}

void MenuSetUnsupported()
{
    g_unsupported = true;
}

static void DrawNotice(ID2D1DeviceContext* dc, const OverlayDrawContext& ctx)
{
    Style& st = g_style;
    float s = st.scale;
    float x0 = ctx.width - 900 * s, x1 = ctx.width - 24 * s, y0 = 50 * s, y1 = y0 + 260 * s;
    dc->FillRectangle(D2D1::RectF(x0, y0, x1, y1), st.panel);
    Text(dc, L"Character Creator", st.title, D2D1::RectF(x0 + 36 * s, y0 + 24 * s, x1, y0 + 80 * s), st.gold);
    // The build on the notice: it is the first thing a report needs.
    const BYTE* game = (const BYTE*)GetModuleHandleA(NULL);
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(game + ((const IMAGE_DOS_HEADER*)game)->e_lfanew);
    wchar_t notice[256];
    swprintf_s(notice, L"This version of the game is not supported by this version of Character Creator. "
        L"Nothing has been changed. Please check the mod page for an update. (Game build %08lX)",
        (unsigned long)nt->FileHeader.TimeDateStamp);
    Text(dc, notice,
        st.note, D2D1::RectF(x0 + 36 * s, y0 + 96 * s, x1 - 36 * s, y1 - 60 * s), st.text);
    wchar_t close[64];
    swprintf_s(close, L"[%s] Close", HotkeyName(g_char));
    Text(dc, close, st.big, D2D1::RectF(x0 + 36 * s, y1 - 56 * s, x1, y1 - 16 * s), st.dim);
}

// The restart notice, top right, while the editor is closed.
static void DrawRestartNotice(ID2D1DeviceContext* dc, const OverlayDrawContext& ctx)
{
    if (g_restartNotice.empty() || GetTickCount() - g_restartNoticeAt > RESTART_NOTICE_MS)
    {
        OverlaySetDrawing(false);
        return;
    }

    Style& st = g_style;
    float s = st.scale;
    float x0 = ctx.width - 900 * s, x1 = ctx.width - 24 * s, y0 = 50 * s, y1 = y0 + 120 * s;
    st.panel->SetStartPoint(D2D1::Point2F(x0 - 160 * s, 0));
    st.panel->SetEndPoint(D2D1::Point2F(x1, 0));
    dc->FillRectangle(D2D1::RectF(x0 - 160 * s, y0, x1, y1), st.panel);
    dc->DrawLine(D2D1::Point2F(x0 - 40 * s, y0), D2D1::Point2F(x1, y0), st.line, 1.2f * s);
    dc->DrawLine(D2D1::Point2F(x0 - 40 * s, y1), D2D1::Point2F(x1, y1), st.line, 1.2f * s);
    Text(dc, L"Restart required", st.title, D2D1::RectF(x0, y0 + 10 * s, x1, y0 + 58 * s), st.gold);
    Text(dc, g_restartNotice, st.caption, D2D1::RectF(x0, y0 + 62 * s, x1, y1 - 12 * s), st.text);
}

template <typename T> static void ReleaseDrawing(T*& p)
{
    if (p)
    {
        p->Release();
        p = NULL;
    }
}

// The overlay made its drawing objects anew (the game changed its swap
// chain): everything made with the old ones goes.
static void ForgetDrawing()
{
    Style& st = g_style;
    ReleaseDrawing(st.title);
    ReleaseDrawing(st.body);
    ReleaseDrawing(st.caption);
    ReleaseDrawing(st.tab);
    ReleaseDrawing(st.big);
    ReleaseDrawing(st.gold);
    ReleaseDrawing(st.text);
    ReleaseDrawing(st.dim);
    ReleaseDrawing(st.line);
    ReleaseDrawing(st.tabOff);
    ReleaseDrawing(st.tabOn);
    ReleaseDrawing(st.cell);
    ReleaseDrawing(st.iconCell);
    ReleaseDrawing(st.swatch);
    ReleaseDrawing(st.barBack);
    ReleaseDrawing(st.panel);
    st = {};

    for (auto& icon : g_icons)
        ReleaseDrawing(icon.second);

    g_icons.clear();
}

void MenuDraw(const OverlayDrawContext& ctx)
{
    static unsigned generation = 0;

    if (ctx.generation != generation)
    {
        if (generation)
            ForgetDrawing();

        generation = ctx.generation;
    }

    if (!g_style.ready)
    {
        MakeStyle(ctx);

        if (!g_style.ready)
            return;
    }

    if (g_unsupported)
    {
        DrawNotice(ctx.dc, ctx);
        return;
    }

    if (!OverlayVisible())
    {
        AcquireSRWLockExclusive(&g_lock);
        DrawRestartNotice(ctx.dc, ctx);
        ReleaseSRWLockExclusive(&g_lock);
        return;
    }

    AcquireSRWLockExclusive(&g_lock);   // drawing also scrolls the grid

    ID2D1DeviceContext* dc = ctx.dc;
    Style& st = g_style;
    float s = st.scale;

    const Tab& tab = TABS[g_tab];
    const Page& page = CurrentPage();
    std::vector<Item> items;
    int selected;
    BuildItems(page, &items, &selected);

    // Panel on the right
    float x0 = ctx.width - (PANEL_WIDTH + 24) * s, x1 = ctx.width - 24 * s;
    float y0 = 50 * s, y1 = ctx.height - 50 * s;
    float fadeX = x0 - PANEL_FADE * s;
    st.panel->SetStartPoint(D2D1::Point2F(fadeX, 0));
    st.panel->SetEndPoint(D2D1::Point2F(x1, 0));
    dc->FillRectangle(D2D1::RectF(fadeX, y0, x1, y1), st.panel);
    dc->DrawLine(D2D1::Point2F(fadeX + 70 * s, y0), D2D1::Point2F(x1, y0), st.line, 1.2f * s);
    dc->DrawLine(D2D1::Point2F(fadeX + 70 * s, y1), D2D1::Point2F(x1, y1), st.line, 1.2f * s);

    // Title: "Hair 1/3: Hair 12 / 61"
    wchar_t title[256];

    if (page.kind == PAGE_SLIDERS)
        swprintf_s(title, L"%s  |  %s %d/%d: %s", CHARACTER_NAMES[g_char], TabLabel(tab), g_page[g_tab] + 1,
            tab.pageCount, PageLabel(tab, g_page[g_tab]));
    else
        swprintf_s(title, L"%s  |  %s %d/%d: %s %d / %d", CHARACTER_NAMES[g_char], TabLabel(tab), g_page[g_tab] + 1,
            tab.pageCount, PageLabel(tab, g_page[g_tab]), selected + 1, (int)items.size());

    Text(dc, title, st.title, D2D1::RectF(x0, y0 + 18 * s, x1, y0 + 70 * s), st.gold);

    // Sub-tabs and key guide
    std::wstring subs;

    // Tabs with many pages show only the neighbours of the current one.
    int current = g_page[g_tab];
    int first = 0, last = tab.pageCount - 1;

    if (tab.pageCount > 4)
    {
        first = current > 0 ? current - 1 : 0;
        last = current + 1 < tab.pageCount ? current + 1 : current;

        if (first > 0)
            subs += L"<  ";
    }

    for (int i = first; i <= last; ++i)
    {
        if (i > first) subs += L"  |  ";
        subs += i == current ? std::wstring(L"[ ") + PageLabel(tab, i) + L" ]" : PageLabel(tab, i);
    }

    if (last < tab.pageCount - 1)
        subs += L"  >";

    float gx0 = x0 + 24 * s, gx1 = x1 - 24 * s;
    Text(dc, subs, st.caption, D2D1::RectF(gx0, y0 + 76 * s, gx1, y0 + 104 * s), st.text);
    Text(dc, L"Tab: area    Q / E: page    Arrows: choose    R: face / body    G: armor    Mouse: turn", st.caption,
        D2D1::RectF(gx0, y0 + 104 * s, gx1, y0 + 132 * s), st.dim);

    // Tab bar
    const int perRow = (TAB_COUNT + TAB_ROWS - 1) / TAB_ROWS;
    float tabTop = y0 + 144 * s, tabH = 36 * s, tabGap = 4 * s;
    float tabW = (gx1 - gx0 - tabGap * (perRow - 1)) / perRow;

    for (int i = 0; i < TAB_COUNT; ++i)
    {
        float tx = gx0 + (i % perRow) * (tabW + tabGap);
        float ty = tabTop + (i / perRow) * (tabH + tabGap);
        D2D1_RECT_F r = D2D1::RectF(tx, ty, tx + tabW, ty + tabH);
        dc->FillRectangle(r, i == g_tab ? st.tabOn : st.tabOff);
        Text(dc, TabLabel(TABS[i]), st.tab, r, i == g_tab ? st.gold : st.dim);
    }

    float contentTop = tabTop + TAB_ROWS * (tabH + tabGap) + 16 * s;
    float footerTop = y1 - 76 * s;

    if (page.kind == PAGE_SLIDERS)
    {
        // One row per value: name, bar, number
        float rowH = 64 * s;

        for (int i = 0; i < page.sliderCount; ++i)
        {
            int index = page.sliders[i];
            bool height = index == SLIDER_HEIGHT || index == SLIDER_HEAD_SIZE;
            bool underwear = index == SLIDER_UNDERWEAR;
            bool body = IsBodySlider(index);
            bool face = IsFaceSlider(index) || body;
            int lo = 0, hi = 100, value;

            if (height)
            {
                lo = HEIGHT_MIN;
                hi = HEIGHT_MAX;
                value = index == SLIDER_HEIGHT ? IdentityHeight(g_char) : IdentityHeadSize(g_char);
            }
            else if (underwear)
            {
                hi = 1;
                value = IdentityHideUnderwear(g_char) ? 1 : 0;
            }
            else if (face)
            {
                lo = -100;
                hi = 100;
                value = body ? BodyValue(g_char, SLIDER_BODY - index) : FaceValue(g_char, SLIDER_FACE - index);
            }
            else
            {
                const DecorationParam& p = g_data.params[index];
                lo = p.known ? p.min : 0;
                hi = p.known && p.max > lo ? p.max : 100;
                value = g_view.decoration[index];
            }

            float ry = contentTop + i * rowH;
            bool on = i == g_sliderRow;

            Text(dc, on ? std::wstring(L"[ ") + page.sliderNames[i] + L" ]" : page.sliderNames[i], st.body,
                D2D1::RectF(gx0, ry, gx0 + 190 * s, ry + 40 * s), on ? st.gold : st.text);

            float bx0 = gx0 + 196 * s, bx1 = gx1 - 80 * s, by = ry + 14 * s;
            float fill = (float)(value - lo) / (float)(hi - lo);
            dc->FillRectangle(D2D1::RectF(bx0, by, bx1, by + 12 * s), st.barBack);
            dc->FillRectangle(D2D1::RectF(bx0, by, bx0 + (bx1 - bx0) * fill, by + 12 * s), on ? st.gold : st.dim);

            wchar_t number[16];
            if (height)
                swprintf_s(number, value ? L"%+d%%" : L"0%%", value);
            else if (underwear)
                swprintf_s(number, value ? L"On" : L"Off");
            else if (face)
                swprintf_s(number, value ? L"%+d" : L"0", value);
            else
                swprintf_s(number, L"%d", value);
            Text(dc, number, st.big, D2D1::RectF(bx1 + 10 * s, ry, gx1, ry + 40 * s), on ? st.gold : st.text);
        }

        Text(dc, L"Up / Down: value     Left / Right: adjust     Shift: x10", st.caption,
            D2D1::RectF(gx0, contentTop + page.sliderCount * rowH + 10 * s, gx1, contentTop + page.sliderCount * rowH + 40 * s), st.dim);
    }
    else
    {
        // Grid of options
        float cellW = (gx1 - gx0) / GRID_COLUMNS;
        float cellH = 190 * s;
        // The Presets pages' note is always there: the rows stop above it.
        bool presets = page.kind == PAGE_PRESET_LOAD || page.kind == PAGE_PRESET_SAVE;
        int visibleRows = (int)((footerTop - (presets ? 52 * s : 0) - contentTop) / cellH);

        if (visibleRows < 1) visibleRows = 1;

        int selRow = selected < 0 ? 0 : selected / GRID_COLUMNS;

        if (selRow < g_scrollRow) g_scrollRow = selRow;
        if (selRow >= g_scrollRow + visibleRows) g_scrollRow = selRow - visibleRows + 1;

        int budget = 6;

        for (int row = 0; row < visibleRows; ++row)
        {
            for (int col = 0; col < GRID_COLUMNS; ++col)
            {
                int i = (g_scrollRow + row) * GRID_COLUMNS + col;

                if (i >= (int)items.size())
                    break;

                const Item& it = items[i];
                float cx = gx0 + col * cellW, cy = contentTop + row * cellH;
                D2D1_RECT_F box = D2D1::RectF(cx + 8 * s, cy + 4 * s, cx + cellW - 8 * s, cy + cellH - 40 * s);
                bool on = i == selected;

                if (it.hasColor)
                {
                    st.swatch->SetColor(D2D1::ColorF(it.r / 255.0f, it.g / 255.0f, it.b / 255.0f));
                    dc->FillRectangle(box, st.swatch);
                }
                else if (ID2D1Bitmap* icon = Icon(it.icon, &budget))
                {
                    // The icons are JPEG on this colour: an opaque tile, so
                    // no scene shows through beside them and not on them.
                    dc->FillRectangle(box, st.iconCell);
                    D2D1_SIZE_F size = icon->GetSize();
                    float bw = box.right - box.left, bh = box.bottom - box.top;
                    float k = min(bw / size.width, bh / size.height);
                    float iw = size.width * k, ih = size.height * k;
                    float ix = box.left + (bw - iw) / 2, iy = box.top + (bh - ih) / 2;
                    dc->DrawBitmap(icon, D2D1::RectF(ix, iy, ix + iw, iy + ih));
                }
                else
                {
                    dc->FillRectangle(box, st.cell);
                    Text(dc, it.label, st.big, box, on ? st.gold : st.dim);
                }

                if (on)
                    dc->DrawRectangle(box, st.gold, 2.5f * s);

                Text(dc, on ? L"[ " + it.label + L" ]" : it.label, st.caption,
                    D2D1::RectF(cx, cy + cellH - 38 * s, cx + cellW, cy + cellH - 8 * s), on ? st.gold : st.text);
            }
        }

        if (items.empty())
            Text(dc, L"Nothing to choose here for this character", st.big,
                D2D1::RectF(gx0, contentTop, gx1, contentTop + 60 * s), st.dim);
    }

    // Footer
    const wchar_t* note = NULL;

    if (page.kind == PAGE_GENDER || page.kind == PAGE_RACE)
    {
        bool pending = FilterGender() != g_gender || FilterRace() != g_race ||
            (g_gender == GENDER_FEMALE && IdentityFemaleMoves(g_char) != IdentityStartFemaleMoves(g_char));

        note = pending
            ? L"Chosen for the next start. Restart the game to see this gender and race."
            : L"Gender and race change skeleton, animations and body: they apply after restarting the game.";
    }

    if (page.kind == PAGE_SLIDERS && page.sliders[0] == SLIDER_HEIGHT)
    {
        note = IdentityHeight(g_char) != IdentityLoadedHeight(g_char) || IdentityHeadSize(g_char) != IdentityLoadedHeadSize(g_char)
            ? L"Preview: restart the game so the body and animations fit."
            : L"Height and head size show at once; after a change, restart the game so the body and animations fit.";
    }

    bool bodyPage = page.kind == PAGE_SLIDERS && IsBodySlider(page.sliders[0]);
    bool facePage = page.kind == PAGE_SLIDERS && (IsFaceSlider(page.sliders[0]) || bodyPage);

    if (facePage)
        note = bodyPage ? L"The body changes a moment after you stop, clothes and armor with it. Only your character changes, not NPCs. X: reset this page."
                        : L"The face changes a moment after you stop. Only your character's face changes, not NPCs'. A new head starts unsculpted. X: reset this page.";

    // Only when it matters: the note would sit over the labels of the list's last row.
    if (page.kind == PAGE_EYES && EyesOwnHeadsOff())
        note = L"Eye colour is off: another mod (Cloak Remover or similar) replaces the game's part table.";

    if (page.kind == PAGE_PRESET_LOAD)
        note = L"A slot's look shows a moment after you stop on it; None takes it back. Each race and gender has 10 slots, shared with the Barber edition.";

    if (page.kind == PAGE_PRESET_SAVE)
        note = L"Pick a slot, then press Space: your look is kept in it as the editor closes. Esc saves nothing.";

    wchar_t absent[160];

    if (!note && (page.kind == PAGE_COLOR || page.kind == PAGE_TYPE || page.kind == PAGE_SLIDERS) && !facePage &&
        !GameCharacterHasValues(g_char))
    {
        swprintf_s(absent, L"%s has no colours yet: they are being set up - colours and tattoos work in a moment.",
            CHARACTER_NAMES[g_char]);
        note = absent;
    }

    // Before any other note: nothing else on the page shows while they are away.
    if (!GameCharacterPresent(g_char) && GamePackageMissing())
        note = L"The mod's game files are not loaded: apply Character Creator in DMM (or another mod replaces them).";
    else if (!GameCharacterPresent(g_char))
    {
        swprintf_s(absent, L"%s is not in the game right now: changes are saved and applied when they appear.",
            CHARACTER_NAMES[g_char]);
        note = absent;
    }

    // Notes may take two lines.
    if (note)
        Text(dc, note, st.note, D2D1::RectF(gx0, footerTop - 52 * s, gx1, footerTop - 4 * s), st.dim);

    dc->DrawLine(D2D1::Point2F(gx0, footerTop), D2D1::Point2F(gx1, footerTop), st.line, 1.0f * s);
    std::wstring keys;

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        if (HotkeyName(ch)[0])
            keys += std::wstring(keys.empty() ? L"[" : L"    [") + HotkeyName(ch) + L"] " + CHARACTER_NAMES[ch];

    keys += L"    [Shift+X] Reset all";
    Text(dc, L"[Space] Keep     [Esc] Cancel", st.big, D2D1::RectF(x0, footerTop + 6 * s, x1, footerTop + 40 * s), st.text);
    Text(dc, keys.c_str(), st.caption, D2D1::RectF(x0, footerTop + 40 * s, x1, y1 - 6 * s), st.dim);

    ReleaseSRWLockExclusive(&g_lock);
}
