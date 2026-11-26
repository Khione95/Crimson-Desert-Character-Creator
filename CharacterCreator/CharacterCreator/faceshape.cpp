#include "pch.h"
#include "faceshape.h"
#include "bodyfile.h"
#include "game.h"
#include "headspare.h"
#include "log.h"
#include "switches.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct FaceMove
{
    uint8_t slider;
    uint32_t bone;
    float dx, dy, dz;
};

struct FacePrint
{
    int gender;         // 0 men's rig, 1 women's
    float pos[9];       // FACE_PRINT_BONES' positions
    float tag[3];       // FACE_TAG_BONE's, unmarked
};

#include "faceshape_data.inc"

// A loaded face shape: records of 0x90 bytes, one per face bone.
static const size_t RECORD = 0x90;
static const size_t RECORD_MATRIX_POSITION = 0x30;  // the local matrix's last row
static const size_t RECORD_POSITION = 0x5C;
static const size_t RECORD_HASH = 0x80;
static const float PRINT_TOLERANCE = 3e-4f;         // the loaded floats differ from the file's slightly

// A refresh waits for the character to have been in the world this long (a
// head swap during loading froze the loading screen, see game.cpp).
static const DWORD SETTLE_MS = 20000;
static volatile LONG g_shapeWrites[CHARACTER_COUNT] = {};
static const DWORD QUIET_MS = 350;                  // after the last slider change

static SRWLOCK g_lock = SRWLOCK_INIT;
static int8_t g_value[CHARACTER_COUNT][FACE_SLIDER_COUNT];
static int8_t g_savedValue[CHARACTER_COUNT][FACE_SLIDER_COUNT];
static LONG g_version[CHARACTER_COUNT];
static LONG g_written[CHARACTER_COUNT];             // the version last written (0: none to write)
static DWORD g_changedAt[CHARACTER_COUNT];

struct Block
{
    uintptr_t base;                     // the first record
    int print;
    int mark;                           // the copy's mark: 1 Kliff's, 2 Damiane's, 3 Oongka's, 0 the game's
    std::vector<uint32_t> hashes;       // per record
    std::vector<float> original;        // 3 floats per record: the shape as loaded
    std::vector<float> written;         // what was written last
};

static std::vector<Block> g_blocks;
static int g_shownPrints[CHARACTER_COUNT][2] = { { -2, -2 }, { -2, -2 }, { -2, -2 } };
static DWORD g_presentSince[CHARACTER_COUNT];
static DWORD g_refreshDue[CHARACTER_COUNT];
static bool g_rebuildSeen[CHARACTER_COUNT];
static DWORD g_nextSearch[CHARACTER_COUNT];        // a shape not loaded yet is looked for again later
static const DWORD SEARCH_AGAIN_MS = 5000;
static int g_lastMeshes[CHARACTER_COUNT] = { -2, -2, -2 };
static DWORD g_rescanAt[CHARACTER_COUNT];
static int g_rescans[CHARACTER_COUNT];
static const DWORD RESCAN_AFTER_MS = 1200;
static const DWORD RESCAN_AGAIN_MS = 3000;
static bool g_bodySwapped[CHARACTER_COUNT];        // once per time in the world
static DWORD g_bodyBackAt[CHARACTER_COUNT];
static uint8_t g_bodyBackTo[CHARACTER_COUNT];
static const DWORD BODY_AWAY_MS = 1000;

static bool Valid(int ch, int slider)
{
    return ch >= 0 && ch < CHARACTER_COUNT && slider >= 0 && slider < FACE_SLIDER_COUNT;
}

int FaceSliderCount()
{
    return FACE_SLIDER_COUNT;
}

int FaceValue(int ch, int slider)
{
    return Valid(ch, slider) ? g_value[ch][slider] : 0;
}

bool FaceAny(int ch)
{
    for (int i = 0; ch >= 0 && ch < CHARACTER_COUNT && i < FACE_SLIDER_COUNT; ++i)
        if (g_value[ch][i])
            return true;

    return false;
}

static int Clamp(int value)
{
    return value < -100 ? -100 : value > 100 ? 100 : value;
}

void FaceSetValue(int ch, int slider, int value)
{
    if (!Valid(ch, slider))
        return;

    AcquireSRWLockExclusive(&g_lock);
    g_value[ch][slider] = (int8_t)Clamp(value);
    g_changedAt[ch] = GetTickCount();
    ++g_version[ch];
    ReleaseSRWLockExclusive(&g_lock);
}

void FaceResetAll(int ch)
{
    for (int i = 0; i < FACE_SLIDER_COUNT; ++i)
        if (FaceValue(ch, i))
            FaceSetValue(ch, i, 0);
}

void FaceSetLoaded(int ch, int slider, int value)
{
    if (!Valid(ch, slider))
        return;

    g_value[ch][slider] = g_savedValue[ch][slider] = (int8_t)Clamp(value);
    ++g_version[ch];
}

bool FaceChangedSinceSave(int ch)
{
    return ch >= 0 && ch < CHARACTER_COUNT && memcmp(g_value[ch], g_savedValue[ch], sizeof(g_value[ch])) != 0;
}

void FaceMarkSaved(int ch)
{
    if (ch >= 0 && ch < CHARACTER_COUNT)
        memcpy(g_savedValue[ch], g_value[ch], sizeof(g_value[ch]));
}

// ---------------------------------------------------------------------------
// Finding a loaded face shape
// ---------------------------------------------------------------------------

static std::unordered_set<uint32_t> g_faceBones;

static bool IsFaceBone(uint32_t hash)
{
    if (g_faceBones.empty())
        g_faceBones.insert(FACE_BONES, FACE_BONES + sizeof(FACE_BONES) / sizeof(FACE_BONES[0]));

    return g_faceBones.count(hash) != 0;
}

static bool Near3(const float* a, const float* b)
{
    for (int i = 0; i < 3; ++i)
        if (fabsf(a[i] - b[i]) > PRINT_TOLERANCE)
            return false;

    return true;
}

// The block around a record of the print's first bone, if it is that shape
// with that mark (each character's lists name their own copy of a shape, its
// tag bone moved by FACE_TAG_STEP x the mark, tools/private_shapes.py): its
// first record and record count. (Plain memory reads, inside ScanRegion's
// __try: no C++ objects here.)
static bool BlockBounds(uintptr_t record, uintptr_t start, uintptr_t end, int print, int mark, uintptr_t* firstOut,
                        size_t* countOut)
{
    uintptr_t first = record;

    while (first - RECORD >= start && IsFaceBone(*(const uint32_t*)(first - RECORD + RECORD_HASH)))
        first -= RECORD;

    uintptr_t last = record;

    while (last + 2 * RECORD <= end && IsFaceBone(*(const uint32_t*)(last + RECORD + RECORD_HASH)))
        last += RECORD;

    size_t count = (last - first) / RECORD + 1;

    if (count < 150 || count > 300)
        return false;

    const FacePrint& p = FACE_PRINTS[print];
    int matched = 0;
    bool marked = false;

    for (size_t i = 0; i < count; ++i)
    {
        uintptr_t r = first + i * RECORD;
        uint32_t hash = *(const uint32_t*)(r + RECORD_HASH);

        // A live shape has each position twice (the matrix's last row, then
        // the position) and the matrix's corner 1: a copy left in freed
        // memory is not written to.
        const float* m = (const float*)(r + RECORD_MATRIX_POSITION);
        const float* q = (const float*)(r + RECORD_POSITION);

        if (fabsf(m[0] - q[0]) > 1e-5f || fabsf(m[1] - q[1]) > 1e-5f || fabsf(m[2] - q[2]) > 1e-5f || m[3] != 1.0f)
            return false;

        for (int b = 0; b < 3; ++b)
            if (hash == FACE_PRINT_BONES[b] && Near3(q, p.pos + 3 * b))
                ++matched;

        if (hash == FACE_TAG_BONE)
            marked = fabsf(q[0] - p.tag[0]) <= PRINT_TOLERANCE && fabsf(q[1] - p.tag[1]) <= PRINT_TOLERANCE &&
                     fabsf(q[2] - (p.tag[2] + mark * FACE_TAG_STEP)) <= FACE_TAG_STEP / 3;
    }

    // Two of the three: the game moves some eye bones of a loaded shape itself.
    if (matched < 2 || !marked)
        return false;

    *firstOut = first;
    *countOut = count;
    return true;
}

// The shapes of a print with a mark in one memory region (at most max of them).
static int ScanRegion(uintptr_t start, size_t size, int print, int mark, uintptr_t* firsts, size_t* counts, int max)
{
    int found = 0;

    __try
    {
        uintptr_t end = start + size;

        for (uintptr_t r = (start + 15) & ~(uintptr_t)15; r + RECORD <= end && found < max; r += 16)
        {
            if (*(const uint32_t*)(r + RECORD_HASH) != FACE_PRINT_BONES[0] ||
                !Near3((const float*)(r + RECORD_POSITION), FACE_PRINTS[print].pos))
                continue;

            if (BlockBounds(r, start, end, print, mark, &firsts[found], &counts[found]))
            {
                r = firsts[found] + counts[found] * RECORD - 16;
                ++found;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    return found;
}

static bool CopyRecords(uintptr_t first, size_t count, uint32_t* hashes, float* positions)
{
    __try
    {
        for (size_t i = 0; i < count; ++i)
        {
            uintptr_t r = first + i * RECORD;
            hashes[i] = *(const uint32_t*)(r + RECORD_HASH);
            memcpy(&positions[i * 3], (const void*)(r + RECORD_POSITION), 12);
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static std::vector<Block> FindShapes(int print, int mark)
{
    std::vector<Block> found;
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t address = 0x10000;
    DWORD started = GetTickCount();

    while (VirtualQuery((LPCVOID)address, &mbi, sizeof(mbi)))
    {
        uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;

        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && mbi.Protect == PAGE_READWRITE)
        {
            uintptr_t firsts[8];
            size_t counts[8];
            int n = ScanRegion((uintptr_t)mbi.BaseAddress, mbi.RegionSize, print, mark, firsts, counts, 8);

            for (int i = 0; i < n; ++i)
            {
                Block b;
                b.base = firsts[i];
                b.print = print;
                b.mark = mark;
                b.hashes.resize(counts[i]);
                b.original.resize(counts[i] * 3);

                if (CopyRecords(b.base, counts[i], b.hashes.data(), b.original.data()))
                {
                    b.written = b.original;
                    found.push_back(b);
                }
            }
        }

        if (next <= address)
            break;

        address = next;
    }

    Log("face shape: print %d (mark %d) found %d time(s) in %lu ms", print, mark, (int)found.size(), GetTickCount() - started);
    return found;
}

// The block still holds the shape: the same bones. (Its positions are not
// compared: the game moves some eye bones itself, and a shape read again
// after the plugin wrote it would take the sliders for the head's own shape.)
static bool StillThere(const Block& b)
{
    __try
    {
        for (size_t i = 0; i < b.hashes.size(); ++i)
        {
            uintptr_t r = b.base + i * RECORD;
            const float* m = (const float*)(r + RECORD_MATRIX_POSITION);
            const float* q = (const float*)(r + RECORD_POSITION);

            if (*(const uint32_t*)(r + RECORD_HASH) != b.hashes[i] || m[3] != 1.0f ||
                fabsf(m[0] - q[0]) > 1e-5f || fabsf(m[1] - q[1]) > 1e-5f || fabsf(m[2] - q[2]) > 1e-5f)
                return false;
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// The shape's positions as first loaded, per print and mark: a copy found later
// may be an old one the sliders were written to (the game keeps those in memory
// looking alive, and reads the file again when a head comes back).
static std::unordered_map<int, std::vector<float>> g_faceBase;

// The loaded copies of a print with a mark: the known ones still there. A new
// search if there are none, or on rescan (a head or body swapped, or a head
// rebuilt: the game may have read the shape again, and uses that copy).
static std::vector<Block*> Shapes(int print, int mark, bool rescan = false)
{
    std::vector<Block*> out;

    for (size_t i = 0; i < g_blocks.size();)
    {
        if (!StillThere(g_blocks[i]))
        {
            g_blocks.erase(g_blocks.begin() + i);
            continue;
        }

        ++i;
    }

    for (Block& b : g_blocks)
        if (b.print == print && b.mark == mark)
            out.push_back(&b);

    if (!out.empty() && !rescan)
        return out;

    out.clear();

    for (Block& b : FindShapes(print, mark))
    {
        bool known = false;

        for (const Block& k : g_blocks)
            known = known || k.base == b.base;

        if (known)
            continue;

        std::vector<float>& base = g_faceBase[print * 4 + mark];

        if (base.empty())
            base = b.original;
        else if (base.size() == b.original.size())
            b.original = base;

        g_blocks.push_back(b);
    }

    for (Block& b : g_blocks)
        if (b.print == print && b.mark == mark)
            out.push_back(&b);

    return out;
}

// ---------------------------------------------------------------------------
// Writing the sliders
// ---------------------------------------------------------------------------

// Writes the positions that differ from the last written ones (both copies
// of each: the matrix's last row and the position).
static bool WritePositions(uintptr_t base, size_t count, const float* target, const float* written)
{
    __try
    {
        for (size_t i = 0; i < count; ++i)
        {
            if (memcmp(&target[i * 3], &written[i * 3], 12) == 0)
                continue;

            uintptr_t r = base + i * RECORD;
            memcpy((void*)(r + RECORD_MATRIX_POSITION), &target[i * 3], 12);
            memcpy((void*)(r + RECORD_POSITION), &target[i * 3], 12);
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// The number of bones moved (0: the shape already as wanted), -1 if it
// could not be written.
static int Write(Block& b, const int8_t* values)
{
    const FaceMove* moves = FACE_PRINTS[b.print].gender ? FACE_MOVES_WOMEN : FACE_MOVES_MEN;
    size_t count = FACE_PRINTS[b.print].gender ? sizeof(FACE_MOVES_WOMEN) / sizeof(FaceMove)
                                               : sizeof(FACE_MOVES_MEN) / sizeof(FaceMove);
    std::unordered_map<uint32_t, size_t> record;

    for (size_t i = 0; i < b.hashes.size(); ++i)
        record[b.hashes[i]] = i;

    std::vector<float> target = b.original;

    for (size_t m = 0; m < count; ++m)
    {
        int v = values[moves[m].slider];
        auto it = record.find(moves[m].bone);

        if (!v || it == record.end())
            continue;

        float* p = &target[it->second * 3];
        p[0] += moves[m].dx * v / 100.0f;
        p[1] += moves[m].dy * v / 100.0f;
        p[2] += moves[m].dz * v / 100.0f;
    }

    int moved = 0;

    for (size_t i = 0; i < b.hashes.size(); ++i)
        moved += memcmp(&target[i * 3], &b.written[i * 3], 12) != 0;

    if (moved && !WritePositions(b.base, b.hashes.size(), target.data(), b.written.data()))
        return -1;

    b.written = target;
    return moved;
}

// ---------------------------------------------------------------------------
// Body Shape
// ---------------------------------------------------------------------------
//
// A body's shape loads like a face's (0x90-byte records). The sliders move,
// turn and size bones, as the game's own body types do. On a rebuild the game
// builds a bone as its matrix rows (with its place) times its parent's whole
// matrix: a size on a bone's rows reaches its children along the parent's
// axes, their places too; the rotation at +0x4C and the shape scale at +0x68
// are not read again (in game, 2026-11-02: "bodyrule", then Muscle making
// women's arms long). So a bone's rows are its size x turn x rows as loaded x
// one over its parent's size (on the parent's axes), its place over the
// parent's size: each bone ends up with its own size, turn and place.

static const size_t RECORD_SCALE = 0x40;
static const size_t RECORD_ROWS = 48;       // the matrix's first three rows, bytes
static const int BODY_WRITTEN = 12;         // per record: position, log size, turn, the parent's log size
static const float BODY_LOG_SIZE_LIMIT = 1.2f;  // a bone's size stays within x0.3..x3.3

static int8_t g_bodyValue[CHARACTER_COUNT][BODY_SLIDER_COUNT];
static int8_t g_savedBodyValue[CHARACTER_COUNT][BODY_SLIDER_COUNT];
static bool g_bodyTouched[CHARACTER_COUNT];     // a shape of theirs was changed: it goes back when the sliders do

// Body Shape baked into the characters' copies of the shape files (bodyfile.h)
// as the game starts, and again when the values change (a save with others
// loaded), each time with a stamp of its own: a copy in memory tells by its
// stamp which file it was read from, and only the difference to that file's
// values is written into it. Stamp 0 is the package's file, without values.
static const int BODY_PRINT_COUNT = (int)(sizeof(BODY_PRINTS) / sizeof(BODY_PRINTS[0]));
static int8_t g_stampValue[CHARACTER_COUNT][BODY_PRINT_COUNT][BODY_STAMPS + 1][BODY_SLIDER_COUNT];
static bool g_stampKnown[CHARACTER_COUNT][BODY_PRINT_COUNT][BODY_STAMPS + 1];
static int8_t g_diskValue[CHARACTER_COUNT][BODY_SLIDER_COUNT];     // in the character's files now
static bool g_diskKnown[CHARACTER_COUNT];                           // CC writes them (DMM serves them)
static int g_diskStamp[CHARACTER_COUNT];
static int g_lastStamp[CHARACTER_COUNT];
static const DWORD FILE_QUIET_MS = 3000;    // the files follow the sliders once they rest this long
static const DWORD LOAD_WINDOW_MS = 30000;  // after a character appears: the game may still read the files
static const DWORD LOOK_AGAIN_MS = 60000;   // after the files are written: a copy of an older one may be shown
static DWORD g_diskWrittenAt[CHARACTER_COUNT];
static int8_t g_keptValue[CHARACTER_COUNT][BODY_SLIDER_COUNT];     // as last written to body_shape.txt
static std::string g_keptPath;
static bool g_faceTouched[CHARACTER_COUNT];
static int g_shownBody[CHARACTER_COUNT] = { -2, -2, -2 };

struct BodyBlock
{
    uintptr_t base;
    int print;
    int mark;
    std::vector<uint32_t> hashes;
    std::vector<float> rows;        // 12 floats per record, as loaded
    std::vector<float> scale;       // 3 floats per record, as loaded
    std::vector<float> pos;         // 3 floats per record, as loaded
    std::vector<int> parent;        // the parent's record (-1: none in the shape)
    std::vector<float> written;     // BODY_WRITTEN floats per record: what is written now
    int stamp;                      // of the file it was read from (bodyfile.h)
};

// The parent of each bone, by name hash, per gender.
static const std::unordered_map<uint32_t, uint32_t>& BodyParents(bool women)
{
    static std::unordered_map<uint32_t, uint32_t> parents[2];
    std::unordered_map<uint32_t, uint32_t>& out = parents[women ? 1 : 0];

    if (out.empty())
    {
        const uint32_t(*table)[2] = women ? BODY_PARENTS_WOMEN : BODY_PARENTS_MEN;
        size_t count = women ? sizeof(BODY_PARENTS_WOMEN) / sizeof(BODY_PARENTS_WOMEN[0]) : sizeof(BODY_PARENTS_MEN) / sizeof(BODY_PARENTS_MEN[0]);

        for (size_t i = 0; i < count; ++i)
            out[table[i][0]] = table[i][1];
    }

    return out;
}

static void FindBodyParents(BodyBlock& b)
{
    const std::unordered_map<uint32_t, uint32_t>& parents = BodyParents(BODY_PRINTS[b.print].gender != 0);
    std::unordered_map<uint32_t, int> record;

    for (size_t i = 0; i < b.hashes.size(); ++i)
        record[b.hashes[i]] = (int)i;

    b.parent.assign(b.hashes.size(), -1);

    for (size_t i = 0; i < b.hashes.size(); ++i)
    {
        auto p = parents.find(b.hashes[i]);
        auto r = p != parents.end() ? record.find(p->second) : record.end();

        if (r != record.end())
            b.parent[i] = r->second;
    }
}

static std::vector<BodyBlock> g_bodies;
static std::unordered_set<uint32_t> g_bodyBones;

static bool IsBodyBone(uint32_t hash)
{
    if (g_bodyBones.empty())
        g_bodyBones.insert(BODY_BONES, BODY_BONES + sizeof(BODY_BONES) / sizeof(BODY_BONES[0]));

    return g_bodyBones.count(hash) != 0;
}

int BodySliderCount()
{
    return BODY_SLIDER_COUNT;
}

int BodyValue(int ch, int slider)
{
    return ch >= 0 && ch < CHARACTER_COUNT && slider >= 0 && slider < BODY_SLIDER_COUNT ? g_bodyValue[ch][slider] : 0;
}

bool BodyAny(int ch)
{
    for (int i = 0; ch >= 0 && ch < CHARACTER_COUNT && i < BODY_SLIDER_COUNT; ++i)
        if (g_bodyValue[ch][i])
            return true;

    return false;
}

void BodySetValue(int ch, int slider, int value)
{
    if (ch < 0 || ch >= CHARACTER_COUNT || slider < 0 || slider >= BODY_SLIDER_COUNT)
        return;

    AcquireSRWLockExclusive(&g_lock);
    g_bodyValue[ch][slider] = (int8_t)Clamp(value);
    g_changedAt[ch] = GetTickCount();
    ++g_version[ch];
    ReleaseSRWLockExclusive(&g_lock);
}

void BodySetLoaded(int ch, int slider, int value)
{
    if (ch < 0 || ch >= CHARACTER_COUNT || slider < 0 || slider >= BODY_SLIDER_COUNT)
        return;

    g_bodyValue[ch][slider] = g_savedBodyValue[ch][slider] = (int8_t)Clamp(value);
    ++g_version[ch];
}

bool BodyChangedSinceSave(int ch)
{
    return ch >= 0 && ch < CHARACTER_COUNT && memcmp(g_bodyValue[ch], g_savedBodyValue[ch], sizeof(g_bodyValue[ch])) != 0;
}

void BodyMarkSaved(int ch)
{
    if (ch >= 0 && ch < CHARACTER_COUNT)
        memcpy(g_savedBodyValue[ch], g_bodyValue[ch], sizeof(g_bodyValue[ch]));
}

// Another body fits the mark bone's place better: some bodies' mark bones lie
// about one mark step apart (phm_00_nude_40_6001 and phm_00_nude_00_0001), so
// Damiane's copy of one passed for Kliff's of the other, and got his values.
static bool OtherPrintFitsBetter(int print, int mark, const float* tag)
{
    const BodyPrint& p = BODY_PRINTS[print];
    float own = fabsf(tag[2] - (p.tag[2] + mark * FACE_TAG_STEP));

    for (int other = 0; other < BODY_PRINT_COUNT; ++other)
    {
        const BodyPrint& o = BODY_PRINTS[other];

        if (other == print || o.records != p.records || o.gender != p.gender ||
            fabsf(tag[0] - o.tag[0]) > PRINT_TOLERANCE || fabsf(tag[1] - o.tag[1]) > PRINT_TOLERANCE)
            continue;

        for (int m = 0; m <= CHARACTER_COUNT; ++m)
            if (fabsf(tag[2] - (o.tag[2] + m * FACE_TAG_STEP)) + 1e-5f < own)
                return true;
    }

    return false;
}

// The block around a record of the mark bone, if it is the body with that
// mark: the mark bone where it should be, as many records as the file has.
static bool BodyBounds(uintptr_t record, uintptr_t start, uintptr_t end, int print, int mark, uintptr_t* firstOut)
{
    const BodyPrint& p = BODY_PRINTS[print];
    const float* tag = (const float*)(record + RECORD_POSITION);

    if (fabsf(tag[0] - p.tag[0]) > PRINT_TOLERANCE || fabsf(tag[1] - p.tag[1]) > PRINT_TOLERANCE ||
        fabsf(tag[2] - (p.tag[2] + mark * FACE_TAG_STEP)) > FACE_TAG_STEP / 3 || OtherPrintFitsBetter(print, mark, tag))
        return false;

    uintptr_t first = record;

    while (first - RECORD >= start && IsBodyBone(*(const uint32_t*)(first - RECORD + RECORD_HASH)))
        first -= RECORD;

    uintptr_t last = record;

    while (last + 2 * RECORD <= end && IsBodyBone(*(const uint32_t*)(last + RECORD + RECORD_HASH)))
        last += RECORD;

    if ((last - first) / RECORD + 1 != (size_t)p.records)
        return false;

    for (uintptr_t r = first; r <= last; r += RECORD)
    {
        const float* m = (const float*)(r + RECORD_MATRIX_POSITION);
        const float* q = (const float*)(r + RECORD_POSITION);

        if (fabsf(m[0] - q[0]) > 1e-5f || fabsf(m[1] - q[1]) > 1e-5f || fabsf(m[2] - q[2]) > 1e-5f || m[3] != 1.0f)
            return false;
    }

    *firstOut = first;
    return true;
}

static int ScanBodyRegion(uintptr_t start, size_t size, int print, int mark, uintptr_t* firsts, int max)
{
    int found = 0;

    __try
    {
        uintptr_t end = start + size;

        for (uintptr_t r = (start + 15) & ~(uintptr_t)15; r + RECORD <= end && found < max; r += 16)
            if (*(const uint32_t*)(r + RECORD_HASH) == BODY_TAG_BONE && BodyBounds(r, start, end, print, mark, &firsts[found]))
                ++found;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }

    return found;
}

static bool CopyBodyRecords(uintptr_t first, size_t count, uint32_t* hashes, float* rows, float* scale, float* pos)
{
    __try
    {
        for (size_t i = 0; i < count; ++i)
        {
            uintptr_t r = first + i * RECORD;
            hashes[i] = *(const uint32_t*)(r + RECORD_HASH);
            memcpy(&rows[i * 12], (const void*)r, RECORD_ROWS);
            memcpy(&scale[i * 3], (const void*)(r + RECORD_SCALE), 12);
            memcpy(&pos[i * 3], (const void*)(r + RECORD_POSITION), 12);
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static bool BodyStillThere(const BodyBlock& b)
{
    __try
    {
        for (size_t i = 0; i < b.hashes.size(); ++i)
        {
            uintptr_t r = b.base + i * RECORD;
            const float* m = (const float*)(r + RECORD_MATRIX_POSITION);
            const float* q = (const float*)(r + RECORD_POSITION);

            if (*(const uint32_t*)(r + RECORD_HASH) != b.hashes[i] || m[3] != 1.0f ||
                fabsf(m[0] - q[0]) > 1e-5f || fabsf(m[1] - q[1]) > 1e-5f || fabsf(m[2] - q[2]) > 1e-5f)
                return false;

            // Still the character's: a block freed and used again for another
            // copy of the same body (another character's, an NPC's) has the
            // same bones, its mark bone elsewhere.
            if (b.hashes[i] == BODY_TAG_BONE && fabsf(q[2] - (BODY_PRINTS[b.print].tag[2] + b.mark * FACE_TAG_STEP)) > FACE_TAG_STEP / 3)
                return false;
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// A body's rows, scale and positions as first loaded, per print and mark (see g_faceBase).
struct BodyBase
{
    std::vector<float> rows, scale, pos;
};

static std::unordered_map<int, BodyBase> g_bodyBase;

// A bone the sliders write: moved by one, or the child of one (made up for its size).
static bool SliderMovesBone(bool women, uint32_t bone)
{
    const BodyMove* moves = women ? BODY_MOVES_WOMEN : BODY_MOVES_MEN;
    size_t count = women ? sizeof(BODY_MOVES_WOMEN) / sizeof(BodyMove) : sizeof(BODY_MOVES_MEN) / sizeof(BodyMove);
    const std::unordered_map<uint32_t, uint32_t>& parents = BodyParents(women);
    auto p = parents.find(bone);
    uint32_t parent = p != parents.end() ? p->second : 0;

    for (size_t m = 0; m < count; ++m)
        if (moves[m].bone == bone || (parent && moves[m].bone == parent))
            return true;

    return false;
}

static int BodyBaseKey(int print, int mark, int stamp)
{
    return (print * 4 + mark) * (BODY_STAMPS + 1) + stamp;
}

// The stamp of the file a copy was read from (bodyfile.h): its mark bone's place.
static int StampOf(const BodyBlock& b)
{
    for (size_t i = 0; i < b.hashes.size(); ++i)
        if (b.hashes[i] == BODY_TAG_BONE)
        {
            long x = lroundf((b.pos[i * 3] - BODY_PRINTS[b.print].tag[0]) / BODY_STAMP_STEP);
            long y = lroundf((b.pos[i * 3 + 1] - BODY_PRINTS[b.print].tag[1]) / BODY_STAMP_STEP);
            return x >= 0 && x < BODY_STAMP_SIDE && y >= 0 && y < BODY_STAMP_SIDE ? (int)(x + y * BODY_STAMP_SIDE) : 0;
        }

    return 0;
}

// A new copy starts from the first loaded values (of a copy of the same file)
// on the bones the sliders change: an old copy holds what was written to it,
// which is written over.
static void FromBodyBase(BodyBlock& b)
{
    BodyBase& base = g_bodyBase[BodyBaseKey(b.print, b.mark, b.stamp)];

    if (base.rows.empty())
    {
        base.rows = b.rows;
        base.scale = b.scale;
        base.pos = b.pos;
        return;
    }

    if (base.rows.size() != b.rows.size())
        return;

    bool women = BODY_PRINTS[b.print].gender != 0;

    for (size_t i = 0; i < b.hashes.size(); ++i)
    {
        if (!SliderMovesBone(women, b.hashes[i]) || (memcmp(&b.rows[i * 12], &base.rows[i * 12], RECORD_ROWS) == 0 &&
                                                     memcmp(&b.scale[i * 3], &base.scale[i * 3], 12) == 0 &&
                                                     memcmp(&b.pos[i * 3], &base.pos[i * 3], 12) == 0))
            continue;

        memcpy(&b.rows[i * 12], &base.rows[i * 12], RECORD_ROWS);
        memcpy(&b.scale[i * 3], &base.scale[i * 3], 12);
        memcpy(&b.pos[i * 3], &base.pos[i * 3], 12);

        for (int k = 0; k < BODY_WRITTEN; ++k)
            b.written[i * BODY_WRITTEN + k] = 1e30f;    // differs from anything wanted
    }
}

static std::vector<BodyBlock*> BodyShapes(int print, int mark, bool rescan = false)
{
    for (size_t i = 0; i < g_bodies.size();)
    {
        if (!BodyStillThere(g_bodies[i]))
        {
            g_bodies.erase(g_bodies.begin() + i);
            continue;
        }

        ++i;
    }

    std::vector<BodyBlock*> out;

    for (BodyBlock& b : g_bodies)
        if (b.print == print && b.mark == mark)
            out.push_back(&b);

    if (!out.empty() && !rescan)
        return out;

    out.clear();

    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t address = 0x10000;
    DWORD started = GetTickCount();
    int found = 0;

    while (VirtualQuery((LPCVOID)address, &mbi, sizeof(mbi)))
    {
        uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;

        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && mbi.Protect == PAGE_READWRITE)
        {
            uintptr_t firsts[8];
            int n = ScanBodyRegion((uintptr_t)mbi.BaseAddress, mbi.RegionSize, print, mark, firsts, 8);

            for (int i = 0; i < n; ++i)
            {
                bool known = false;

                for (const BodyBlock& k : g_bodies)
                    known = known || k.base == firsts[i];

                if (known)
                    continue;

                size_t count = (size_t)BODY_PRINTS[print].records;
                BodyBlock b;
                b.base = firsts[i];
                b.print = print;
                b.mark = mark;
                b.hashes.resize(count);
                b.rows.resize(count * 12);
                b.scale.resize(count * 3);
                b.pos.resize(count * 3);
                b.written.assign(count * BODY_WRITTEN, 0.0f);

                if (CopyBodyRecords(b.base, count, b.hashes.data(), b.rows.data(), b.scale.data(), b.pos.data()))
                {
                    b.stamp = StampOf(b);
                    FindBodyParents(b);
                    FromBodyBase(b);
                    g_bodies.push_back(b);
                    ++found;
                    Log("body shape: a copy of print %d (mark %d) read from the file with stamp %d", print, mark, b.stamp);
                }
            }
        }

        if (next <= address)
            break;

        address = next;
    }

    Log("body shape: print %d (mark %d) found %d time(s) in %lu ms", print, mark, found, GetTickCount() - started);

    for (BodyBlock& b : g_bodies)
        if (b.print == print && b.mark == mark)
            out.push_back(&b);

    return out;
}

// A rotation vector's matrix (column form, Rodrigues).
static void TurnMatrix(const float* w, float c[3][3])
{
    float angle = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);

    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            c[i][j] = i == j ? 1.0f : 0.0f;

    if (angle < 1e-8f)
        return;

    float x = w[0] / angle, y = w[1] / angle, z = w[2] / angle;
    float s = sinf(angle), v = 1.0f - cosf(angle);
    float k[3][3] = { { 0, -z, y }, { z, 0, -x }, { -y, x, 0 } };

    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            float kk = k[i][0] * k[0][j] + k[i][1] * k[1][j] + k[i][2] * k[2][j];
            c[i][j] += s * k[i][j] + v * kk;
        }
}

// Writes the records whose wanted change differs from what is written: the
// rows turned (row a of the new rows is sum over j of C[j][a] x row j: the
// turn in the bone's own frame), sized along the new axes and each column over
// the parent's size on that axis; the scale with them; the position, over the
// parent's size, in both places it is kept.
static bool WriteBodyRecords(const BodyBlock& b, const float* target)
{
    __try
    {
        for (size_t i = 0; i < b.hashes.size(); ++i)
        {
            const float* f = &target[i * BODY_WRITTEN];

            if (memcmp(f, &b.written[i * BODY_WRITTEN], BODY_WRITTEN * sizeof(float)) == 0)
                continue;

            uintptr_t r = b.base + i * RECORD;
            float* m = (float*)r;
            float* s = (float*)(r + RECORD_SCALE);
            float* p = (float*)(r + RECORD_POSITION);
            const float* rows = &b.rows[i * 12];
            float c[3][3];
            TurnMatrix(f + 6, c);

            float over[3] = { expf(-f[9]), expf(-f[10]), expf(-f[11]) };

            for (int a = 0; a < 3; ++a)
            {
                float size = expf(f[3 + a]);

                for (int k = 0; k < 3; ++k)
                    m[a * 4 + k] = (c[0][a] * rows[k] + c[1][a] * rows[4 + k] + c[2][a] * rows[8 + k]) * size * over[k];

                s[a] = b.scale[i * 3 + a] * size * over[a];
            }

            for (int k = 0; k < 3; ++k)
                m[12 + k] = p[k] = (b.pos[i * 3 + k] + f[k]) * over[k];
        }

        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// A slider takes its +100 or -100 end, by its share; several sliders on a
// bone add up (positions, log sizes, turn vectors). Every bone whose parent is
// sized is written too (never CC's mark bone: copies are found by it).
static int WriteBody(BodyBlock& b, const int8_t* values)
{
    bool women = BODY_PRINTS[b.print].gender != 0;
    const BodyMove* moves = women ? BODY_MOVES_WOMEN : BODY_MOVES_MEN;
    size_t count = women ? sizeof(BODY_MOVES_WOMEN) / sizeof(BodyMove) : sizeof(BODY_MOVES_MEN) / sizeof(BodyMove);
    std::unordered_map<uint32_t, size_t> record;

    for (size_t i = 0; i < b.hashes.size(); ++i)
        record[b.hashes[i]] = i;

    std::vector<float> target(b.hashes.size() * BODY_WRITTEN, 0.0f);

    // The shape as loaded already has the values its file was baked with: only
    // the difference goes into memory (the character's mark tells whose file,
    // its stamp which).
    static const int8_t NONE[BODY_SLIDER_COUNT] = {};
    const int8_t* baked = b.mark >= 1 && b.mark <= CHARACTER_COUNT && g_stampKnown[b.mark - 1][b.print][b.stamp]
        ? g_stampValue[b.mark - 1][b.print][b.stamp] : NONE;

    for (size_t m = 0; m < 2 * count; ++m)
    {
        const BodyMove& move = moves[m % count];
        int v = m < count ? values[move.slider] : baked[move.slider];
        auto it = record.find(move.bone);

        if (!v || (v > 0) != (move.end == 0) || it == record.end())
            continue;

        float share = (v > 0 ? v : -v) / 100.0f * (m < count ? 1.0f : -1.0f);
        float* f = &target[it->second * BODY_WRITTEN];

        for (int k = 0; k < 3; ++k)
        {
            f[k] += move.pos[k] * share;
            f[3 + k] += move.scale[k] * share;
            f[6 + k] += move.turn[k] * share;
        }
    }

    for (size_t i = 0; i < b.hashes.size(); ++i)
        for (int k = 3; k < 6; ++k)
        {
            float& f = target[i * BODY_WRITTEN + k];
            f = f < -BODY_LOG_SIZE_LIMIT ? -BODY_LOG_SIZE_LIMIT : f > BODY_LOG_SIZE_LIMIT ? BODY_LOG_SIZE_LIMIT : f;
        }

    for (size_t i = 0; i < b.hashes.size(); ++i)
    {
        float* f = &target[i * BODY_WRITTEN];

        if (b.hashes[i] == BODY_TAG_BONE)
        {
            memset(f, 0, BODY_WRITTEN * sizeof(float));
            continue;
        }

        if (b.parent[i] >= 0)
            memcpy(f + 9, &target[b.parent[i] * BODY_WRITTEN + 3], 3 * sizeof(float));
    }

    int moved = 0;

    for (size_t i = 0; i < b.hashes.size(); ++i)
        moved += memcmp(&target[i * BODY_WRITTEN], &b.written[i * BODY_WRITTEN], BODY_WRITTEN * sizeof(float)) != 0;

    if (moved && !WriteBodyRecords(b, target.data()))
        return -1;

    b.written = target;
    return moved;
}

// Research builds without the package (CC does not know the characters then):
// the sliders go to the controller that stands in for them (game.cpp), on
// their own head and body.
static bool StandIn(int ch)
{
#if CC_RESEARCH
    return !GameCharacterPresent(ch) && GameResearchStandIn(ch);
#else
    (void)ch;
    return false;
#endif
}

static bool Present(int ch)
{
    return GameCharacterPresent(ch) || StandIn(ch);
}

// The look the shapes are for: at the barber, what its copy shows.
static bool ShownLook(int ch, Appearance* look)
{
#if CC_BARBER
    uintptr_t controller;
    bool preview;
    return GameBarberLook(ch, look, &controller, &preview);
#else
    return GameReadAppearance(ch, look);
#endif
}

static void RefreshHead(int ch)
{
#if CC_RESEARCH
    if (StandIn(ch))
    {
        GameResearchRebuild(ch);
        return;
    }
#endif
    GameRequestRebuild(ch);
}

// The prints of the character's head (slot 1) and face details (slot 5).
static void CurrentPrints(int ch, int prints[2])
{
    prints[0] = prints[1] = -1;
    Appearance look;

    if (StandIn(ch))
    {
        prints[0] = FACE_OPTION_PRINT[ch][0][0];
        return;
    }

    if (!ShownLook(ch, &look))
        return;

    // A spare (headspare.h) has the face shape of the head it was made.
    int head = look.mesh[MESH_HEAD] != MESH_NONE && HeadSpareIs(ch, look.mesh[MESH_HEAD]) ? HeadSpareHead(ch, look.mesh[MESH_HEAD]) : look.mesh[MESH_HEAD];

    if (head >= 0 && head != MESH_NONE)
        prints[0] = FACE_OPTION_PRINT[ch][0][head];

    if (look.mesh[MESH_WHISKERS] != MESH_NONE)
        prints[1] = FACE_OPTION_PRINT[ch][1][look.mesh[MESH_WHISKERS]];

    if (prints[1] == prints[0])
        prints[1] = -1;
}

// The print of the character's body (slot 0; their own when it is empty).
static int CurrentBody(int ch)
{
    Appearance look;
    int own = BODY_OWN_OPTION[ch];

    if (StandIn(ch) || !ShownLook(ch, &look) || look.mesh[MESH_BODY] == MESH_NONE)
        return own >= 0 ? BODY_OPTION_PRINT[ch][own] : -1;

    return BODY_OPTION_PRINT[ch][look.mesh[MESH_BODY]];
}

// The values differ from those a copy of the shown body was read with (its
// stamp), or, before one is found, from those in the character's files.
static bool BodyDiffers(int ch, const int8_t* values, int body)
{
    static const int8_t NONE[BODY_SLIDER_COUNT] = {};

    if (body < 0 || body >= BODY_PRINT_COUNT)
        return false;

    bool found = false;

    for (const BodyBlock& b : g_bodies)
        if (b.print == body && b.mark == ch + 1)
        {
            found = true;

            if (memcmp(values, g_stampKnown[ch][body][b.stamp] ? g_stampValue[ch][body][b.stamp] : NONE, BODY_SLIDER_COUNT) != 0)
                return true;
        }

    // None found yet: the files' values, or any while the files were written
    // a moment ago (the game may have read the body just before: its copy is
    // looked for and given the difference).
    if (found)
        return false;

    return memcmp(values, g_diskKnown[ch] ? g_diskValue[ch] : NONE, BODY_SLIDER_COUNT) != 0 ||
        (g_diskWrittenAt[ch] && GetTickCount() - g_diskWrittenAt[ch] < LOOK_AGAIN_MS);
}

// The values written for the next start (body_shape.txt: "<character> <slider> <value>").
static void KeepBodyValues()
{
    bool same = true;

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        same = same && memcmp(g_keptValue[ch], g_bodyValue[ch], BODY_SLIDER_COUNT) == 0;

    FILE* f = NULL;

    if (same || g_keptPath.empty() || fopen_s(&f, g_keptPath.c_str(), "w") != 0 || !f)
        return;

    fprintf(f, "# Body Shape as last set, baked into the body files when the game starts\n");

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        for (int i = 0; i < BODY_SLIDER_COUNT; ++i)
            if (g_bodyValue[ch][i])
                fprintf(f, "%d %d %d\n", ch, i, g_bodyValue[ch][i]);

    fclose(f);
    memcpy(g_keptValue, g_bodyValue, sizeof(g_keptValue));
}

static int WriteBodyFile(int ch, int print, const int8_t* values, int stamp)
{
    bool women = BODY_PRINTS[print].gender != 0;
    BodySkeleton s;
    s.moves = women ? BODY_MOVES_WOMEN : BODY_MOVES_MEN;
    s.moveCount = women ? sizeof(BODY_MOVES_WOMEN) / sizeof(BodyMove) : sizeof(BODY_MOVES_MEN) / sizeof(BodyMove);
    s.parents = women ? BODY_PARENTS_WOMEN : BODY_PARENTS_MEN;
    s.rest = women ? BODY_REST_WOMEN : BODY_REST_MEN;
    s.bones = women ? sizeof(BODY_PARENTS_WOMEN) / sizeof(BODY_PARENTS_WOMEN[0]) : sizeof(BODY_PARENTS_MEN) / sizeof(BODY_PARENTS_MEN[0]);
    s.markBone = BODY_TAG_BONE;

    // The character's copy: the game's file with _zk, _zd or _zo.
    std::string path = std::string("character/binary/skeletonvariation/") + BODY_PRINTS[print].path;
    path.insert(path.size() - 5, std::string("_z") + "kdo"[ch]);
    return BodyFileWrite(path.c_str(), s, values, BODY_SLIDER_COUNT, stamp);
}

// Every body in the character's list: whichever the save wears reads its
// values from the file. The values are the character's, for any body; the
// body `first` (the one worn) first, the game may be about to read it.
static int WriteCharacterFiles(int ch, const int8_t* values, int stamp, int* files, int first = -1)
{
    bool done[BODY_PRINT_COUNT] = {};
    int written = 0;
    *files = 0;

    for (int option = -1; option < 256; ++option)
    {
        int print = option < 0 ? first : BODY_OPTION_PRINT[ch][option];

        if (print < 0 || print >= BODY_PRINT_COUNT || done[print])
            continue;

        done[print] = true;
        int r = WriteBodyFile(ch, print, values, stamp);

        if (r < 0)
            continue;

        ++*files;
        written += r;
        memcpy(g_stampValue[ch][print][stamp], values, BODY_SLIDER_COUNT);
        g_stampKnown[ch][print][stamp] = true;

        // A stamp used again: its first copy is that of the new file.
        if (stamp)
            g_bodyBase.erase(BodyBaseKey(print, ch + 1, stamp));
    }

    return written;
}

// A stamp for the character's next files: none for no values; else the next
// one not used yet this session (a copy not found yet may hold any earlier
// one). -1: all used (the files then stay as they are until a restart).
static int NextStamp(int ch, const int8_t* values)
{
    static const int8_t NONE[BODY_SLIDER_COUNT] = {};

    if (memcmp(values, NONE, BODY_SLIDER_COUNT) == 0)
        return 0;

    if (g_lastStamp[ch] >= BODY_STAMPS)
    {
        static bool s_logged[CHARACTER_COUNT];

        if (!s_logged[ch])
        {
            s_logged[ch] = true;
            Log("body file: %S's %d file stamps of this session are used up - the body files follow Body Shape again after a restart",
                CHARACTER_NAMES[ch], BODY_STAMPS);
        }

        return -1;
    }

    return ++g_lastStamp[ch];
}

// The files follow the values (a save with others loaded, the barber's
// sliders), so the next copy the game reads has them baked in: soon after the
// character appears (a load: the game may still be reading its files), else
// once the sliders have rested a while.
static void KeepBodyFiles(int ch, DWORD now)
{
    if (StandIn(ch) || !g_diskKnown[ch])
        return;

    int8_t values[BODY_SLIDER_COUNT];
    memcpy(values, g_bodyValue[ch], sizeof(values));

    if (memcmp(values, g_diskValue[ch], BODY_SLIDER_COUNT) == 0)
        return;

    // Soon after a load the game may read the files any moment: only a short
    // wait, so values that come in steps are written once.
    bool loading = now - g_presentSince[ch] < LOAD_WINDOW_MS;

    if (now - g_changedAt[ch] < (loading ? QUIET_MS : FILE_QUIET_MS))
        return;

    int stamp = NextStamp(ch, values);

    if (stamp < 0)
        return;

    int files = 0;
    int written = WriteCharacterFiles(ch, values, stamp, &files, CurrentBody(ch));
    memcpy(g_diskValue[ch], values, BODY_SLIDER_COUNT);
    g_diskStamp[ch] = stamp;
    g_diskWrittenAt[ch] = now ? now : 1;
    Log("body file: %S's %d body file(s) written again with stamp %d, %d changed%s", CHARACTER_NAMES[ch], files, stamp, written,
        loading ? " (soon after a load)" : "");
}

void BodyShapeStart(const char* dataFolder)
{
    g_keptPath = std::string(dataFolder) + "\\body_shape.txt";
    FILE* f = NULL;

    if (fopen_s(&f, g_keptPath.c_str(), "r") == 0 && f)
    {
        char line[64];
        int ch, slider, value;

        while (fgets(line, sizeof(line), f))
            if (sscanf_s(line, "%d %d %d", &ch, &slider, &value) == 3 && ch >= 0 && ch < CHARACTER_COUNT && slider >= 0 && slider < BODY_SLIDER_COUNT)
                g_keptValue[ch][slider] = (int8_t)Clamp(value);

        fclose(f);
    }

    int files = 0, written = 0;

    // disable.txt "bodyfile": the original files back, Body Shape in memory
    // only (as 9.1.28: it bobs in play), to compare.
    static const int8_t NONE[BODY_SLIDER_COUNT] = {};
    bool off = PartDisabled("bodyfile");

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
    {
        for (int print = 0; print < BODY_PRINT_COUNT; ++print)
            g_stampKnown[ch][print][0] = true;

        const int8_t* values = off ? NONE : g_keptValue[ch];
        int stamp = NextStamp(ch, values), own = 0;
        written += WriteCharacterFiles(ch, values, stamp, &own);
        files += own;
        memcpy(g_diskValue[ch], values, BODY_SLIDER_COUNT);
        g_diskStamp[ch] = stamp;
        g_diskKnown[ch] = own > 0 && !off;
    }

    if (off)
        Log("body shape: disable.txt bodyfile - the original body files back, Body Shape in memory only");

    Log("body shape: %d body file(s) baked as the game starts, %d of them changed", files, written);
}

static void Apply(int ch, DWORD now, bool rescan)
{
    int8_t values[FACE_SLIDER_COUNT];
    int8_t bodyValues[BODY_SLIDER_COUNT];
    AcquireSRWLockShared(&g_lock);
    memcpy(values, g_value[ch], sizeof(values));
    memcpy(bodyValues, g_bodyValue[ch], sizeof(bodyValues));
    LONG version = g_version[ch];
    ReleaseSRWLockShared(&g_lock);

    int prints[2];
    CurrentPrints(ch, prints);
    int shapes = 0, moved = 0;
    bool wantFace = FaceAny(ch) || g_faceTouched[ch];
    int body = CurrentBody(ch);
    bool wantBody = BodyAny(ch) || g_bodyTouched[ch] || BodyDiffers(ch, bodyValues, body);
    KeepBodyValues();

    // The character's own copies (their mark); the stand-in of a research
    // build without the package has the game's own shapes.
    int mark = StandIn(ch) ? 0 : ch + 1;

    for (int print : prints)
    {
        if (print < 0 || !wantFace)
            continue;

        for (Block* b : Shapes(print, mark, rescan))
        {
            int n = Write(*b, values);

            if (n >= 0)
            {
                ++shapes;
                moved += n;
            }
        }
    }

    int bodies = 0;

    if (wantBody && body >= 0)
    {
        // Slot 0 empty (Damiane, Oongka: their file gives the body): their own
        // option, so the list's marked copy is the shape they use.
        Appearance look;

        if (!StandIn(ch) && GameReadAppearance(ch, &look) && look.mesh[MESH_BODY] == MESH_NONE && BODY_OWN_OPTION[ch] >= 0)
            GameSetMesh(ch, MESH_BODY, (uint8_t)BODY_OWN_OPTION[ch]);

        for (BodyBlock* b : BodyShapes(body, mark, rescan))
        {
            int n = WriteBody(*b, bodyValues);

            if (n >= 0)
            {
                ++bodies;
                moved += n;
            }
        }
    }

    g_faceTouched[ch] = g_faceTouched[ch] || (wantFace && shapes);
    g_bodyTouched[ch] = g_bodyTouched[ch] || (wantBody && bodies);

    if ((wantFace && !shapes && (prints[0] >= 0 || prints[1] >= 0)) || (wantBody && !bodies && body >= 0))
    {
        // Not loaded yet (or not found): looked for again in a moment. What
        // was found still shows (a body while the head is not found).
        Log("%S's shape not found in memory (face %d: %d, %d; body %d: %d) - looked for again shortly", CHARACTER_NAMES[ch], shapes, prints[0], prints[1], bodies, body);
        g_nextSearch[ch] = now + SEARCH_AGAIN_MS;

        // A body that comes from the character's base file (their own, or the
        // gender's or race's they were built with): chosen in the list it is the
        // same part, so the game does not read the list's marked copy of its
        // shape. Through another body of the skeleton and back, it does.
        Appearance worn;
        int away = -1;

        // Only for the body they wear: at the barber the print is the copy's, which
        // can read another body for a moment (a man's, while she is a woman), and
        // the swap is on the character.
        if (wantBody && !bodies && body >= 0 && !StandIn(ch) && !g_bodySwapped[ch] &&
            (int)(now - g_presentSince[ch] - SETTLE_MS) >= 0 && GameReadAppearance(ch, &worn) && worn.mesh[MESH_BODY] != MESH_NONE &&
            BODY_OPTION_PRINT[ch][worn.mesh[MESH_BODY]] == body)
        {
            for (int option = 0; option < 255 && away < 0; ++option)
            {
                int other = BODY_OPTION_PRINT[ch][option];

                if (option != worn.mesh[MESH_BODY] && other >= 0 && other != body && BODY_PRINT_FOLDER[other] == BODY_PRINT_FOLDER[body])
                    away = option;
            }

            if (away >= 0 && (uint32_t)away < GameMeshOptionCount(ch, MESH_BODY))
            {
                g_bodySwapped[ch] = true;
                g_bodyBackAt[ch] = now + BODY_AWAY_MS;
                g_bodyBackTo[ch] = worn.mesh[MESH_BODY];
                GameSetMesh(ch, MESH_BODY, (uint8_t)away);
                Log("%S: body through option %d and back to %d, to load its shape", CHARACTER_NAMES[ch], away, worn.mesh[MESH_BODY]);
            }
        }
    }
    else
    {
        g_written[ch] = version;
        g_shownPrints[ch][0] = prints[0];
        g_shownPrints[ch][1] = prints[1];
        g_shownBody[ch] = body;
    }

    // Nothing moved (the shape is already as wanted): no refresh.
    if (!moved)
        return;

    // The game applies a face shape when the head is built: refreshed once
    // the character has settled, unless the game rebuilds the head first.
    DWORD earliest = g_presentSince[ch] + SETTLE_MS;
    g_refreshDue[ch] = (int)(earliest - now) > 0 ? earliest : now;
    g_rebuildSeen[ch] = false;
    InterlockedIncrement(&g_shapeWrites[ch]);
    Log("shape: %S - %d bone(s) changed in %d face and %d body shape(s) (face %d, %d; body %d)", CHARACTER_NAMES[ch], moved, shapes, bodies,
        prints[0], prints[1], body);
}

#if CC_RESEARCH
void FaceResearchTest(int slider, int value, int print)
{
    static int8_t values[FACE_SLIDER_COUNT];

    if (print < 0)
        print = FACE_OPTION_PRINT[CHAR_KLIFF][0][0];

    if (slider < 0 || slider >= FACE_SLIDER_COUNT || print < 0 || print >= (int)(sizeof(FACE_PRINTS) / sizeof(FACE_PRINTS[0])))
    {
        Log("facetest: slider %d / print %d out of range", slider, print);
        return;
    }

    values[slider] = (int8_t)Clamp(value);
    int written = 0;

    for (Block* b : Shapes(print, 0))
        written += Write(*b, values) >= 0 ? 1 : 0;

    Log("facetest: %S = %d on print %d: %d shape(s) written - rebuilding", FACE_SLIDER_NAMES[slider], values[slider], print, written);

    if (written)
        GameResearchRebuild(CHAR_KLIFF);
}

// "bodyrule": how the game builds a body's bones from the records when it
// rebuilds them. Every nude shape file has scale 1 and plain rows; the
// game's body types are in the shape scale (+0x68), positions and rotations.
// Before the sliders scale bones that have children or turn bones: does a
// bone's scale pass to its children, and is a turn read from the rows or
// from the rotation (x, y, z, w; the rows are its matrix transposed)?
static const size_t RECORD_ROTATION = 0x4C;
static const size_t RECORD_FIELDS = 0x80;       // matrix, scale, rotation, position, shape scale, inverse
static const float RULE_SCALE = 1.4f;
static const float RULE_TURN = 0.5236f;         // 30 degrees, about the bone's own z

struct RuleBone
{
    const char* name;
    uint32_t bone;
    uint32_t children[5];
};

// The same in both skeletons (the left thigh has a glute bone more).
static const RuleBone RULE_BONES[4] = {
    { "left thigh", 0xD17D9109u, { 0xAB802677u, 0x5059592Au, 0xF0F857DDu, 0x22D6096Eu, 0xC5C78B07u } },
    { "right thigh", 0xBC1D1337u, { 0x59314D02u, 0xC710E661u, 0x43FE9CB1u, 0x13CD7A95u, 0 } },
    { "left upper arm", 0x9B5DF434u, { 0xB3288A4Bu, 0x908E4D5Cu, 0x53816873u, 0x796B2C68u, 0 } },
    { "right upper arm", 0x24D97B45u, { 0xFEB5E19Bu, 0xA6AB7FEEu, 0x44C419CBu, 0x3DA3820Eu, 0 } },
};

struct RuleSaved
{
    uintptr_t record;
    uint8_t fields[RECORD_FIELDS];
};

static std::vector<RuleSaved> g_ruleSaved;

static void RuleLog(const char* what, uintptr_t r)
{
    const float* m = (const float*)r;
    const float* f = (const float*)(r + RECORD_SCALE);
    Log("bodyrule: %s %08X rows %.4f %.4f %.4f / %.4f %.4f %.4f / %.4f %.4f %.4f, at %.4f %.4f %.4f %.1f | scale %.4f %.4f %.4f, "
        "rotation %.4f %.4f %.4f %.4f, position %.4f %.4f %.4f, shape %.4f %.4f %.4f, inverse %.4f %.4f %.4f",
        what, *(const uint32_t*)(r + RECORD_HASH), m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10], m[12], m[13], m[14], m[15],
        f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12], f[13], f[14], f[15]);
}

static bool RuleCopy(void* to, const void* from, size_t size)
{
    __try
    {
        memcpy(to, from, size);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static void RuleScale(uintptr_t r, float f)
{
    float* m = (float*)r;
    float* s = (float*)(r + RECORD_SCALE);

    for (int axis = 0; axis < 3; ++axis)
    {
        for (int k = 0; k < 3; ++k)
            m[axis * 4 + k] *= f;

        s[axis] *= f;
    }
}

// rec[bone][0] the bone's record, [1..5] its children's (0: none).
static bool RuleApply(const uintptr_t rec[4][6])
{
    __try
    {
        for (int n = 0; n < 4; ++n)
        {
            RuleLog(RULE_BONES[n].name, rec[n][0]);

            for (int k = 1; k < 6; ++k)
                if (rec[n][k])
                    RuleLog("  child", rec[n][k]);
        }

        // Left thigh: its scale alone. Right thigh: the same, its children's
        // rows, scale and positions made smaller by as much.
        RuleScale(rec[0][0], RULE_SCALE);
        RuleScale(rec[1][0], RULE_SCALE);

        for (int k = 1; k < 6; ++k)
        {
            if (!rec[1][k])
                continue;

            RuleScale(rec[1][k], 1.0f / RULE_SCALE);
            float* m = (float*)(rec[1][k] + RECORD_MATRIX_POSITION);
            float* p = (float*)(rec[1][k] + RECORD_POSITION);

            for (int i = 0; i < 3; ++i)
            {
                m[i] /= RULE_SCALE;
                p[i] = m[i];
            }
        }

        float c = cosf(RULE_TURN), s = sinf(RULE_TURN);

        // Left upper arm: its rows turned, the rotation left.
        float* m = (float*)rec[2][0];
        float x[3] = { m[0], m[1], m[2] }, y[3] = { m[4], m[5], m[6] };

        for (int k = 0; k < 3; ++k)
        {
            m[k] = c * x[k] + s * y[k];
            m[4 + k] = -s * x[k] + c * y[k];
        }

        // Right upper arm: its rotation turned (q times the turn about z), the rows left.
        float* q = (float*)(rec[3][0] + RECORD_ROTATION);
        float h = RULE_TURN / 2, sz = sinf(h), w = cosf(h);
        float qx = q[0], qy = q[1], qz = q[2], qw = q[3];
        q[0] = qx * w + qy * sz;
        q[1] = qy * w - qx * sz;
        q[2] = qz * w + qw * sz;
        q[3] = qw * w - qz * sz;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

static bool RuleWrite(const BodyBlock& b)
{
    std::unordered_map<uint32_t, uintptr_t> record;

    for (size_t i = 0; i < b.hashes.size(); ++i)
        record[b.hashes[i]] = b.base + i * RECORD;

    uintptr_t rec[4][6] = {};

    for (int n = 0; n < 4; ++n)
    {
        auto it = record.find(RULE_BONES[n].bone);

        if (it == record.end())
        {
            Log("bodyrule: no %s in the shape", RULE_BONES[n].name);
            return false;
        }

        rec[n][0] = it->second;

        for (int k = 0; k < 5; ++k)
        {
            auto c = RULE_BONES[n].children[k] ? record.find(RULE_BONES[n].children[k]) : record.end();
            rec[n][k + 1] = c != record.end() ? c->second : 0;
        }
    }

    for (int n = 0; n < 4; ++n)
    {
        for (int k = 0; k < 6; ++k)
        {
            if (!rec[n][k])
                continue;

            RuleSaved s;
            s.record = rec[n][k];

            if (!RuleCopy(s.fields, (const void*)s.record, RECORD_FIELDS))
                return false;

            g_ruleSaved.push_back(s);
        }
    }

    return RuleApply(rec);
}

static bool RuleRestore()
{
    for (size_t i = 0; i < g_ruleSaved.size(); ++i)
        if (!RuleCopy((void*)g_ruleSaved[i].record, g_ruleSaved[i].fields, RECORD_FIELDS))
            return false;

    return true;
}

void BodyResearchRule(int ch, int on)
{
    int body = CurrentBody(ch);

    if (body < 0)
    {
        Log("bodyrule: %S has no known body", CHARACTER_NAMES[ch]);
        return;
    }

    int written = 0;

    if (on)
    {
        if (!g_ruleSaved.empty())
        {
            Log("bodyrule: already written (bodyrule 0 first)");
            return;
        }

        for (BodyBlock* b : BodyShapes(body, StandIn(ch) ? 0 : ch + 1, true))
            written += RuleWrite(*b) ? 1 : 0;
    }
    else
    {
        written = RuleRestore() ? (int)g_ruleSaved.size() : 0;
        g_ruleSaved.clear();
    }

    Log("bodyrule %d: %S, body print %d: %d written - rebuilding", on, CHARACTER_NAMES[ch], body, written);

    if (!written)
        return;

    DWORD now = GetTickCount();
    DWORD earliest = g_presentSince[ch] + SETTLE_MS;
    g_refreshDue[ch] = (int)(earliest - now) > 0 ? earliest : now;
    g_rebuildSeen[ch] = false;
    InterlockedIncrement(&g_shapeWrites[ch]);
}
#endif

LONG ShapeWrites(int ch)
{
    return g_shapeWrites[ch];
}

void FacePoll()
{
    if (PartDisabled("faceshape"))
        return;

    DWORD now = GetTickCount();

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
    {
        if (!Present(ch))
        {
            g_presentSince[ch] = 0;
            g_shownPrints[ch][0] = g_shownPrints[ch][1] = -2;
            g_shownBody[ch] = -2;
            g_refreshDue[ch] = 0;
            g_bodySwapped[ch] = false;
            g_bodyBackAt[ch] = 0;
            continue;
        }

        if (!g_presentSince[ch])
            g_presentSince[ch] = now;

        KeepBodyFiles(ch, now);

        // The spare of the head's kind made that head ahead of a reload, which
        // runs on the game's thread (headspare.h).
        Appearance own;

        if (!StandIn(ch) && GameReadAppearance(ch, &own) && own.mesh[MESH_HEAD] != MESH_NONE)
            HeadSpare(ch, own.mesh[MESH_HEAD], false);

        if (g_bodyBackAt[ch])
        {
            if ((int)(now - g_bodyBackAt[ch]) >= 0)
            {
                g_bodyBackAt[ch] = 0;
                GameSetMesh(ch, MESH_BODY, g_bodyBackTo[ch]);
            }

            continue;
        }

        bool rebuilding = GameHeadRebuilding(ch);

        // A head rebuilt, or a head or body swapped: the game may read their
        // shapes again and use the new copies. Looked for twice (the reading
        // can take a moment); the sliders go onto what is found.
        Appearance look;
        int meshes = !StandIn(ch) && ShownLook(ch, &look)
            ? look.mesh[MESH_HEAD] | look.mesh[MESH_WHISKERS] << 8 | look.mesh[MESH_BODY] << 16 : -1;

        if (rebuilding || meshes != g_lastMeshes[ch])
        {
            g_lastMeshes[ch] = meshes;
            g_rescanAt[ch] = now + RESCAN_AFTER_MS;
            g_rescans[ch] = 2;
        }

        if (rebuilding)
        {
            g_rebuildSeen[ch] = true;
            continue;
        }

        if (g_refreshDue[ch] && (int)(now - g_refreshDue[ch]) >= 0)
        {
            if (!g_rebuildSeen[ch])
                RefreshHead(ch);

            g_refreshDue[ch] = 0;
            continue;
        }

        // Nothing to do for a character without sliders whose shape was never changed.
        bool changed = g_written[ch] != g_version[ch];

        int8_t now8[BODY_SLIDER_COUNT];
        memcpy(now8, g_bodyValue[ch], sizeof(now8));
        bool bodyDiffers = BodyAny(ch) || BodyDiffers(ch, now8, CurrentBody(ch));

        if (!changed && !FaceAny(ch) && !bodyDiffers)
            continue;

        if (g_nextSearch[ch] && (int)(now - g_nextSearch[ch]) < 0)
            continue;

        g_nextSearch[ch] = 0;
        int prints[2];
        CurrentPrints(ch, prints);
        bool otherHead = (FaceAny(ch) && (prints[0] != g_shownPrints[ch][0] || prints[1] != g_shownPrints[ch][1])) ||
            (bodyDiffers && CurrentBody(ch) != g_shownBody[ch]);

        bool rescan = g_rescans[ch] && (int)(now - g_rescanAt[ch]) >= 0;

        if (rescan)
        {
            --g_rescans[ch];
            g_rescanAt[ch] = now + RESCAN_AGAIN_MS;
        }

        if ((changed && now - g_changedAt[ch] >= QUIET_MS) || otherHead || rescan)
            Apply(ch, now, rescan);
    }
}
