#include "pch.h"
#include "headspare.h"
#include "bodyfile.h"
#include "characters.h"
#include "eyes.h"
#include "game.h"
#include "log.h"
#include "switches.h"

#include <stdio.h>
#include <string.h>

#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct Head
{
    std::string prefab, shape;  // game paths, as DMM serves them
    int spare = -1;             // the spare option of its kind
};

struct Spare
{
    std::string prefab, shape;
    size_t prefabSize = 0, shapeSize = 0;   // as the game started: DMM may keep the size it saw then
    int madeFor = -1;           // the head it was last made
    DWORD busyUntil = 0;        // switched to: kept for that head until then
    bool spent = false;         // written another size for the next start
    bool writing = false;       // its files are being written (outside the lock)
    int failedFor = -1;         // could not be made this head: not tried again for a while
    DWORD failedAt = 0;
};

// A spare that could not be made a head is tried again for it after this long.
static const DWORD SPARE_RETRY_MS = 60000;

// The barber's copy's head is back from its spare after EYES_AWAY_MS (barbertabs.cpp).
static const DWORD SPARE_BUSY_MS = 4000;

static std::vector<std::pair<std::string, std::string>> g_eyes[CHARACTER_COUNT];   // eye model, its second copy
static std::unordered_map<int, Head> g_heads[CHARACTER_COUNT];                    // by head option
static std::unordered_map<int, Spare> g_spares[CHARACTER_COUNT];                  // by spare option
static SRWLOCK g_lock = SRWLOCK_INIT;

void HeadSpareInit(const char* dataFolder)
{
    FILE* f = NULL;

    if (fopen_s(&f, (std::string(dataFolder) + "\\eye_spares.txt").c_str(), "r") != 0 || !f)
    {
        Log("head spare: no eye_spares.txt - a new eye colour shows through another head");
        return;
    }

    char line[1024];

    while (fgets(line, sizeof(line), f))
    {
        char a[400], b[400];
        int ch = -1, option = -1, spare = -1;

        if (sscanf_s(line, "eye %d %399s %399s", &ch, a, (unsigned)sizeof(a), b, (unsigned)sizeof(b)) == 3 &&
            ch >= 0 && ch < CHARACTER_COUNT && strlen(a) == strlen(b))
            g_eyes[ch].push_back({ a, b });
        else if (sscanf_s(line, "head %d %d %399s %399s %d", &ch, &option, a, (unsigned)sizeof(a), b, (unsigned)sizeof(b), &spare) == 5 &&
                 ch >= 0 && ch < CHARACTER_COUNT)
            g_heads[ch][option] = { a, b, spare };
        else if (sscanf_s(line, "spare %d %d %399s %399s", &ch, &option, a, (unsigned)sizeof(a), b, (unsigned)sizeof(b)) == 4 &&
                 ch >= 0 && ch < CHARACTER_COUNT)
        {
            Spare& s = g_spares[ch][option];
            s.prefab = a;
            s.shape = b;
            std::vector<uint8_t> data;
            s.prefabSize = ServedRead(a, &data) ? data.size() : 0;
            s.shapeSize = ServedRead(b, &data) ? data.size() : 0;
        }
    }

    fclose(f);

    for (int ch = 0; ch < CHARACTER_COUNT; ++ch)
        Log("head spare: %S - %zu heads, %zu eye models, %zu spares", CHARACTER_NAMES[ch], g_heads[ch].size(), g_eyes[ch].size(),
            g_spares[ch].size());
}

static int Replace(std::vector<uint8_t>& data, const std::string& from, const std::string& to)
{
    int n = 0;

    for (size_t i = 0; i + from.size() <= data.size(); ++i)
        if (memcmp(&data[i], from.data(), from.size()) == 0)
        {
            memcpy(&data[i], to.data(), to.size());
            i += from.size() - 1;
            ++n;
        }

    return n;
}

// The spare of the head's kind, within the list the game has loaded (another
// mod's lists may lack the spares); NULL if none.
static Spare* SpareOf(int ch, int head, int* option)
{
    // disable.txt "headspare": another head, as before the spares.
    if (ch < 0 || ch >= CHARACTER_COUNT || EyesOwnHeadsOff() || PartDisabled("headspare"))
        return NULL;

    auto h = g_heads[ch].find(head);

    if (h == g_heads[ch].end())
        return NULL;

    auto s = g_spares[ch].find(h->second.spare);

    if (s == g_spares[ch].end() || s->second.spent || (uint32_t)s->first >= GameMeshOptionCount(ch, MESH_HEAD))
        return NULL;

    *option = s->first;
    return &s->second;
}

int HeadSpare(int ch, int head, bool use)
{
    int option = -1;
    Spare* found = SpareOf(ch, head, &option);

    if (!found)
        return -1;

    AcquireSRWLockExclusive(&g_lock);
    Spare& spare = *found;
    DWORD now = GetTickCount();

    if (spare.madeFor != head)
    {
        // In use with another head (the barber's copy, or the character), being
        // written, or not made this head a moment ago.
        if ((spare.busyUntil && (int)(now - spare.busyUntil) < 0) || spare.writing ||
            (spare.failedFor == head && now - spare.failedAt < SPARE_RETRY_MS))
        {
            ReleaseSRWLockExclusive(&g_lock);
            return -1;
        }

        // The files are written without the lock: the game's thread takes it to
        // switch to a spare (HeadSpareReady), and waited for the disk.
        spare.writing = true;
        spare.madeFor = -1;
        ReleaseSRWLockExclusive(&g_lock);

        const Head& files = g_heads[ch][head];
        std::vector<uint8_t> prefab, shape;
        int eyes = 0;
        bool ok = ServedRead(files.prefab.c_str(), &prefab) && ServedRead(files.shape.c_str(), &shape);

        for (size_t i = 0; ok && i < g_eyes[ch].size(); ++i)
            eyes += Replace(prefab, g_eyes[ch][i].first, g_eyes[ch][i].second);

        // The files keep the size the game started with: DMM may serve that
        // size. Another one is written for the next start, the spare set aside.
        bool sameSize = prefab.size() == spare.prefabSize && shape.size() == spare.shapeSize;
        ok = ok && eyes > 0 && ServedWrite(spare.prefab.c_str(), prefab) && ServedWrite(spare.shape.c_str(), shape);

        AcquireSRWLockExclusive(&g_lock);
        spare.writing = false;

        if (!ok || !sameSize)
        {
            spare.spent = ok;
            spare.failedFor = ok ? -1 : head;
            spare.failedAt = now;
            ReleaseSRWLockExclusive(&g_lock);
            Log(ok ? "head spare: %S's spare %d made head %d for the next start (another size) - another head until then"
                   : "head spare: %S's spare %d could not be made head %d (tried again in a minute)", CHARACTER_NAMES[ch], option, head);
            return -1;
        }

        spare.madeFor = head;
        spare.failedFor = -1;
        Log("head spare: %S's spare %d made head %d with its second eyes", CHARACTER_NAMES[ch], option, head);
    }

    if (use)
        spare.busyUntil = now + SPARE_BUSY_MS;

    ReleaseSRWLockExclusive(&g_lock);
    return option;
}

int HeadSpareReady(int ch, int head)
{
    int option = -1;
    Spare* spare = SpareOf(ch, head, &option);

    if (!spare)
        return -1;

    AcquireSRWLockExclusive(&g_lock);
    bool ready = spare->madeFor == head;

    if (ready)
        spare->busyUntil = GetTickCount() + SPARE_BUSY_MS;

    ReleaseSRWLockExclusive(&g_lock);
    return ready ? option : -1;
}

bool HeadSpareIs(int ch, int option)
{
    return ch >= 0 && ch < CHARACTER_COUNT && g_spares[ch].count(option) != 0;
}

int HeadSpareHead(int ch, int option)
{
    if (!HeadSpareIs(ch, option))
        return -1;

    AcquireSRWLockShared(&g_lock);
    int head = g_spares[ch][option].madeFor;
    ReleaseSRWLockShared(&g_lock);
    return head;
}
