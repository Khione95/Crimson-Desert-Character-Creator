#include "pch.h"
#include "bodyfile.h"
#include "log.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <unordered_map>
#include <vector>

// A shape file: "PAR " and a version byte at 4, the record count at 16, then
// records of 196 bytes: the bone's name hash and 48 floats - world matrix 16,
// local matrix 16, scale 3 (always 1), rotation 4 (x, y, z, w; the local
// rows are its matrix transposed), position 3 (the local matrix's last row),
// shape 3 (the bone's own size: its world rows' lengths), inverse 3 (one over
// the parent's). Version 5 has a second table after it: u32, u32 count, records.
static const size_t RECORD = 196;
static const float LOG_SIZE_LIMIT = 1.2f;   // a bone's size stays within x0.3..x3.3, as in memory

static std::unordered_map<std::string, std::string> g_served;   // game path, lower case -> file
static std::string g_kept;                                       // the originals: <data folder>\shapes

static std::string Lower(std::string s)
{
    for (char& c : s)
        c = (char)tolower((unsigned char)c);

    return s;
}

static bool ReadAll(const std::string& path, std::vector<uint8_t>* out)
{
    FILE* f = NULL;

    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f)
        return false;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    // Shape files and prefabs are small: anything this big is not one.
    if (size <= 0 || size > 64 * 1024 * 1024)
    {
        fclose(f);
        return false;
    }

    out->resize((size_t)size);
    bool ok = fread(out->data(), 1, out->size(), f) == out->size();
    fclose(f);
    return ok;
}

static bool WriteFile(const std::string& path, const std::vector<uint8_t>& data, const char* mode)
{
    FILE* f = NULL;

    if (fopen_s(&f, path.c_str(), mode) != 0 || !f)
        return false;

    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && ok;
}

// Written beside the file, then swapped in: the files are written while the
// game may be reading them (a save loading), and DMM reads the file when the
// game asks, so it must never see it empty or half written. If the swap is
// refused (the file open just then), written over in place, without emptying
// it first when the size stays.
static bool WriteAll(const std::string& path, const std::vector<uint8_t>& data)
{
    std::string next = path + ".cc_new";

    if (WriteFile(next, data, "wb"))
    {
        for (int attempt = 0; attempt < 5; ++attempt)
        {
            if (MoveFileExA(next.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                return true;

            Sleep(20);
        }

        DeleteFileA(next.c_str());
    }

    std::vector<uint8_t> current;
    bool sameSize = ReadAll(path, &current) && current.size() == data.size();
    return WriteFile(path, data, sameSize ? "r+b" : "wb");
}

static uint64_t Hash(const std::vector<uint8_t>& data)
{
    uint64_t h = 1469598103934665603ull;

    for (uint8_t b : data)
        h = (h ^ b) * 1099511628211ull;

    return h;
}

void BodyFileInit(const char* gameFolder, const char* dataFolder)
{
    g_kept = std::string(dataFolder) + "\\shapes";
    std::vector<uint8_t> manifest;

    if (!ReadAll(std::string(gameFolder) + "\\bin64\\dmm\\manifest.tsv", &manifest))
    {
        Log("body file: no DMM manifest - Body Shape is written into memory (it can bob in play)");
        return;
    }

    std::string text(manifest.begin(), manifest.end());
    size_t at = 0;

    while (at < text.size())
    {
        size_t end = text.find_first_of("\r\n", at);
        std::string line = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        at = end == std::string::npos ? text.size() : end + 1;

        if (line.compare(0, 5, "file\t") != 0 || (line.find(".pabc\t") == std::string::npos && line.find(".prefab\t") == std::string::npos))
            continue;

        size_t tab = line.find('\t', 5);

        if (tab != std::string::npos)
            g_served[Lower(line.substr(5, tab - 5))] = line.substr(tab + 1);
    }

    Log("body file: DMM serves %zu shape files and prefabs", g_served.size());
}

bool BodyFileServed(const char* gamePath)
{
    return g_served.count(Lower(gamePath)) != 0;
}

bool ServedRead(const char* gamePath, std::vector<uint8_t>* data)
{
    auto served = g_served.find(Lower(gamePath));
    return served != g_served.end() && ReadAll(served->second, data);
}

bool ServedWrite(const char* gamePath, const std::vector<uint8_t>& data)
{
    auto served = g_served.find(Lower(gamePath));
    std::vector<uint8_t> current;

    if (served == g_served.end())
        return false;

    return (ReadAll(served->second, &current) && current == data) || WriteAll(served->second, data);
}

// What CC wrote into a file: <kept>.written holds the hash of its last write
// and of the one before (written before the file itself, so a game closed
// between the two still finds the file's hash in it).
static void ReadWritten(const std::string& keep, uint64_t written[2])
{
    FILE* f = NULL;

    if (fopen_s(&f, (keep + ".written").c_str(), "r") != 0 || !f)
        return;

    for (int i = 0; i < 2; ++i)
        if (fscanf_s(f, "%llx", &written[i]) != 1)
            written[i] = 0;

    fclose(f);
}

// The file as CC found it: kept in the data folder the first time, and again
// whenever the file is neither that nor what CC last wrote (a new install).
static bool Original(const std::string& gamePath, const std::vector<uint8_t>& current, std::vector<uint8_t>* original)
{
    std::string keep = g_kept + "\\" + gamePath.substr(gamePath.find_last_of('/') + 1);
    std::vector<uint8_t> kept;
    uint64_t written[2] = {};
    ReadWritten(keep, written);
    uint64_t now = Hash(current);

    if (ReadAll(keep, &kept) && (now == Hash(kept) || (written[0] && now == written[0]) || (written[1] && now == written[1])))
    {
        *original = kept;
        return true;
    }

    CreateDirectoryA(g_kept.c_str(), NULL);

    if (!WriteAll(keep, current))
        return false;

    DeleteFileA((keep + ".written").c_str());
    Log("body file: %s kept as the original", keep.c_str());
    *original = current;
    return true;
}

static void Multiply(const float* a, const float* b, float* out)
{
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c] + a[r * 4 + 3] * b[12 + c];
}

static void RigidInverse(const float* a, float* out)
{
    for (int r = 0; r < 3; ++r)
    {
        for (int c = 0; c < 3; ++c)
            out[r * 4 + c] = a[c * 4 + r];

        out[r * 4 + 3] = 0;
    }

    for (int c = 0; c < 3; ++c)
        out[12 + c] = -(a[12] * out[c] + a[13] * out[4 + c] + a[14] * out[8 + c]);

    out[15] = 1;
}

// A rotation vector's matrix (column form, Rodrigues).
static void TurnOf(const float* w, float c[3][3])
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
            c[i][j] += s * k[i][j] + v * (k[i][0] * k[0][j] + k[i][1] * k[1][j] + k[i][2] * k[2][j]);
}

// Rows a of m (12 floats, stride 4) turned in the bone's own frame: row a = sum over j of C[j][a] x row j.
static void TurnRows(float* m, const float c[3][3])
{
    float rows[12];
    memcpy(rows, m, sizeof(rows));

    for (int a = 0; a < 3; ++a)
        for (int k = 0; k < 3; ++k)
            m[a * 4 + k] = c[0][a] * rows[k] + c[1][a] * rows[4 + k] + c[2][a] * rows[8 + k];
}

// x, y, z, w of rotation rows (their matrix transposed is the quaternion's).
static void QuaternionOf(const float* rows, float* q)
{
    float m[3][3];

    for (int i = 0; i < 3; ++i)
    {
        float n = sqrtf(rows[i * 4] * rows[i * 4] + rows[i * 4 + 1] * rows[i * 4 + 1] + rows[i * 4 + 2] * rows[i * 4 + 2]);

        for (int j = 0; j < 3; ++j)
            m[j][i] = rows[i * 4 + j] / (n > 0 ? n : 1);
    }

    float t = m[0][0] + m[1][1] + m[2][2];

    if (t > 0)
    {
        float s = sqrtf(t + 1) * 2;
        q[0] = (m[2][1] - m[1][2]) / s;
        q[1] = (m[0][2] - m[2][0]) / s;
        q[2] = (m[1][0] - m[0][1]) / s;
        q[3] = s / 4;
    }
    else
    {
        int i = m[1][1] > m[0][0] ? 1 : 0;
        i = m[2][2] > m[i][i] ? 2 : i;
        int j = (i + 1) % 3, k = (i + 2) % 3;
        float s = sqrtf(1 + m[i][i] - m[j][j] - m[k][k]) * 2;
        q[i] = s / 4;
        q[j] = (m[j][i] + m[i][j]) / s;
        q[k] = (m[k][i] + m[i][k]) / s;
        q[3] = (m[k][j] - m[j][k]) / s;
    }

    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);

    for (int i = 0; i < 4; ++i)
        q[i] /= n > 0 ? n : 1;
}

struct Wanted
{
    float pos[3], size[3], turn[3];
};

// One table of records: each bone placed by its parent's new rigid world, its
// own size and turn and place changed by the sliders; the bones under a moved
// bone keep their own local place and size. Bones without a change and none
// above them are left as they are. Returns how many records were written.
static int BakeTable(uint8_t* table, size_t count, const BodySkeleton& s, const std::unordered_map<uint32_t, Wanted>& wanted)
{
    std::unordered_map<uint32_t, float*> record;

    for (size_t i = 0; i < count; ++i)
        record[*(uint32_t*)(table + i * RECORD)] = (float*)(table + i * RECORD + 4);

    std::unordered_map<uint32_t, size_t> index;
    std::vector<float> oldRigid(s.bones * 16), newRigid(s.bones * 16), oldSize(s.bones * 3), newSize(s.bones * 3);
    std::vector<char> dirty(s.bones, 0);
    int written = 0;

    for (size_t b = 0; b < s.bones; ++b)
    {
        uint32_t hash = s.parents[b][0];
        index[hash] = b;
        auto pi = s.parents[b][1] ? index.find(s.parents[b][1]) : index.end();
        long p = pi != index.end() ? (long)pi->second : -1;
        auto ri = record.find(hash);
        float* r = ri != record.end() ? ri->second : NULL;
        const float* world = r ? r : s.rest[b];
        float* rigid = &oldRigid[b * 16];

        for (int a = 0; a < 3; ++a)
        {
            float n = sqrtf(world[a * 4] * world[a * 4] + world[a * 4 + 1] * world[a * 4 + 1] + world[a * 4 + 2] * world[a * 4 + 2]);
            oldSize[b * 3 + a] = n;

            for (int k = 0; k < 3; ++k)
                rigid[a * 4 + k] = world[a * 4 + k] / (n > 0 ? n : 1);

            rigid[a * 4 + 3] = 0;
        }

        for (int k = 0; k < 3; ++k)
            rigid[12 + k] = world[12 + k];

        rigid[15] = 1;

        auto wi = wanted.find(hash);
        const Wanted* w = wi != wanted.end() ? &wi->second : NULL;
        dirty[b] = w != NULL || (p >= 0 && dirty[p]);

        if (!dirty[b])
        {
            memcpy(&newRigid[b * 16], rigid, 16 * sizeof(float));
            memcpy(&newSize[b * 3], &oldSize[b * 3], 3 * sizeof(float));
            continue;
        }

        float local[16], inverse[16];

        if (p >= 0)
        {
            RigidInverse(&oldRigid[p * 16], inverse);
            Multiply(rigid, inverse, local);
        }
        else
            memcpy(local, rigid, sizeof(local));

        static const float NO_TURN[3] = { 0, 0, 0 };
        float c[3][3];
        TurnOf(w ? w->turn : NO_TURN, c);

        if (w)
        {
            TurnRows(local, c);

            for (int k = 0; k < 3; ++k)
                local[12 + k] += w->pos[k];
        }

        if (p >= 0)
            Multiply(local, &newRigid[p * 16], &newRigid[b * 16]);
        else
            memcpy(&newRigid[b * 16], local, sizeof(local));

        for (int a = 0; a < 3; ++a)
            newSize[b * 3 + a] = oldSize[b * 3 + a] * (w ? expf(w->size[a]) : 1.0f);

        if (!r || hash == s.markBone)
            continue;

        // The record as the game's own body types have it.
        for (int a = 0; a < 3; ++a)
            for (int k = 0; k < 3; ++k)
                r[a * 4 + k] = newRigid[b * 16 + a * 4 + k] * newSize[b * 3 + a];

        for (int k = 0; k < 3; ++k)
            r[12 + k] = newRigid[b * 16 + 12 + k];

        if (w)
        {
            TurnRows(r + 16, c);

            for (int k = 0; k < 3; ++k)
                r[16 + 12 + k] += w->pos[k];

            QuaternionOf(r + 16, r + 35);
        }

        for (int k = 0; k < 3; ++k)
            r[39 + k] = r[16 + 12 + k];

        for (int k = 0; k < 3; ++k)
            r[42 + k] = newSize[b * 3 + k];

        for (int k = 0; p >= 0 && k < 3; ++k)
            if (fabsf(r[45 + k] * oldSize[p * 3 + k] - 1.0f) < 1e-3f)
                r[45 + k] = 1.0f / newSize[p * 3 + k];

        ++written;
    }

    return written;
}

// The stamp (bodyfile.h): the mark bone's place moved in its world and local
// rows and its position alike.
static void Stamp(uint8_t* table, size_t count, uint32_t markBone, int stamp)
{
    for (size_t i = 0; i < count; ++i)
        if (*(uint32_t*)(table + i * RECORD) == markBone)
        {
            float* r = (float*)(table + i * RECORD + 4);
            float x = (stamp % BODY_STAMP_SIDE) * BODY_STAMP_STEP, y = (stamp / BODY_STAMP_SIDE) * BODY_STAMP_STEP;
            r[12] += x;
            r[13] += y;
            r[28] += x;
            r[29] += y;
            r[39] += x;
            r[40] += y;
        }
}

int BodyFileWrite(const char* gamePath, const BodySkeleton& s, const int8_t* values, int sliderCount, int stamp)
{
    auto served = g_served.find(Lower(gamePath));

    if (served == g_served.end())
        return -1;

    std::vector<uint8_t> current, original;

    if (!ReadAll(served->second, &current) || !Original(gamePath, current, &original))
    {
        Log("body file: %s could not be read or kept", served->second.c_str());
        return -1;
    }

    std::unordered_map<uint32_t, Wanted> wanted;

    for (size_t m = 0; m < s.moveCount; ++m)
    {
        const BodyMove& move = s.moves[m];
        int v = move.slider < sliderCount ? values[move.slider] : 0;

        if (!v || (v > 0) != (move.end == 0) || move.bone == s.markBone)
            continue;

        float share = (v > 0 ? v : -v) / 100.0f;
        Wanted& w = wanted.emplace(move.bone, Wanted{}).first->second;

        for (int k = 0; k < 3; ++k)
        {
            w.pos[k] += move.pos[k] * share;
            w.size[k] += move.scale[k] * share;
            w.turn[k] += move.turn[k] * share;
        }
    }

    for (auto& w : wanted)
        for (float& f : w.second.size)
            f = f < -LOG_SIZE_LIMIT ? -LOG_SIZE_LIMIT : f > LOG_SIZE_LIMIT ? LOG_SIZE_LIMIT : f;

    std::vector<uint8_t> out = original;

    if (!wanted.empty() || stamp)
    {
        if (out.size() < 20 || memcmp(out.data(), "PAR ", 4) != 0 || (out[4] != '4' && out[4] != '5'))
        {
            Log("body file: %s has a layout CC does not know", gamePath);
            return -1;
        }

        size_t count = *(uint32_t*)&out[16];
        size_t first = 20, second = first + count * RECORD + 8;

        if (first + count * RECORD > out.size() || (out[4] == '5' && (second > out.size() || second + *(uint32_t*)&out[second - 4] * RECORD > out.size())))
        {
            Log("body file: %s is shorter than its tables", gamePath);
            return -1;
        }

        int n = BakeTable(&out[first], count, s, wanted);
        Stamp(&out[first], count, s.markBone, stamp);

        if (out[4] == '5')
        {
            n += BakeTable(&out[second], *(uint32_t*)&out[second - 4], s, wanted);
            Stamp(&out[second], *(uint32_t*)&out[second - 4], s.markBone, stamp);
        }

        Log("body file: %s - %zu bone(s) changed by the sliders, %d record(s) written, stamp %d", gamePath, wanted.size(), n, stamp);
    }

    if (out == current)
        return 0;

    // The new hash first, with the current file's: either is CC's.
    std::string keep = g_kept + "\\" + std::string(gamePath).substr(std::string(gamePath).find_last_of('/') + 1);
    FILE* f = NULL;

    if (fopen_s(&f, (keep + ".written").c_str(), "w") == 0 && f)
    {
        fprintf(f, "%llx\n%llx\n", (unsigned long long)Hash(out), (unsigned long long)Hash(current));
        fclose(f);
    }

    if (!WriteAll(served->second, out))
    {
        Log("body file: %s could not be written", served->second.c_str());
        return -1;
    }

    return 1;
}
