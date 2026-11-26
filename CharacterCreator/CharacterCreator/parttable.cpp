#include "pch.h"
#include "parttable.h"
#include "log.h"
#include "game.h"

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

static const char TABLE_FOLDER[] = "character/bin__";
static const char TABLE_FILE[] = "partprefabtable.pappt";

static bool ReadFile(const std::string& path, std::vector<uint8_t>* out)
{
    FILE* f = NULL;

    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f)
        return false;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0 || size > 512 * 1024 * 1024)
    {
        fclose(f);
        return false;
    }

    out->resize((size_t)size);
    bool ok = fread(out->data(), 1, out->size(), f) == out->size();
    fclose(f);
    return ok;
}

static bool U32(const std::vector<uint8_t>& d, size_t pos, uint32_t* out)
{
    if (pos + 4 > d.size())
        return false;

    memcpy(out, &d[pos], 4);
    return true;
}

// The group folders in the order the game looks in them: the names at the
// end of meta/0.papgt ("dmmgen", "dmmsa", "0000", ...), each ended by a zero.
static std::vector<std::string> Groups(const std::vector<uint8_t>& papgt)
{
    std::vector<std::string> groups;
    std::string name;

    for (uint8_t c : papgt)
    {
        bool plain = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '_';

        if (plain)
            name += (char)c;
        else
        {
            if (c == 0 && name.size() >= 4)
                groups.push_back(name);

            name.clear();
        }
    }

    return groups;
}

// A name block: pieces of (u32 parent offset or 0xFFFFFFFF, u8 length, text);
// a name is its parent's name followed by its own text.
struct Names
{
    std::map<uint32_t, std::pair<uint32_t, std::string>> pieces;

    std::string Full(uint32_t offset) const
    {
        std::string text;

        for (int depth = 0; depth < 32; ++depth)
        {
            auto it = pieces.find(offset);

            if (it == pieces.end())
                break;

            text = it->second.second + text;

            if (it->second.first == 0xFFFFFFFF)
                break;

            offset = it->second.first;
        }

        return text;
    }
};

static bool ReadNames(const std::vector<uint8_t>& d, size_t start, size_t size, Names* out)
{
    size_t pos = 0;

    while (pos + 5 <= size)
    {
        uint32_t parent;
        memcpy(&parent, &d[start + pos], 4);
        uint8_t length = d[start + pos + 4];

        if (pos + 5 + length > size)
            return false;

        out->pieces[(uint32_t)pos] = { parent, std::string((const char*)&d[start + pos + 5], length) };
        pos += 5 + length;
    }

    return true;
}

// Since the 2026-10-30 update a piece is (varint distance back to its parent
// piece, 0 for none; u8 length; text).
static bool ReadNamesCompact(const std::vector<uint8_t>& d, size_t start, size_t size, Names* out)
{
    size_t pos = 0;

    while (pos < size)
    {
        size_t piece = pos;
        uint32_t back = 0;
        int shift = 0;

        while (true)
        {
            if (pos >= size || shift > 28)
                return false;

            uint8_t b = d[start + pos++];
            back |= (uint32_t)(b & 0x7F) << shift;
            shift += 7;

            if (!(b & 0x80))
                break;
        }

        if (pos >= size)
            return false;

        uint8_t length = d[start + pos++];

        if (pos + length > size || back > piece)
            return false;

        out->pieces[(uint32_t)piece] = { back ? (uint32_t)(piece - back) : 0xFFFFFFFF,
                                         std::string((const char*)&d[start + pos], length) };
        pos += length;
    }

    return true;
}

// The table's unpacked size in one group's index, 0 if the group does not
// have it, -1 if the index could not be read. compact: the index layout of
// the 2026-10-30 update (compact names, extensions in a list at the end).
static long long TableSize(const std::string& pamtPath, bool compact)
{
    std::vector<uint8_t> d;
    uint32_t archives, size, count;

    if (!ReadFile(pamtPath, &d) || !U32(d, 4, &archives) || archives > 4096)
        return -1;

    size_t pos = 12 + (size_t)archives * 12;
    Names folders, files;
    auto read = compact ? ReadNamesCompact : ReadNames;

    if (!U32(d, pos, &size) || pos + 4 + size > d.size() || !read(d, pos + 4, size, &folders))
        return -1;

    pos += 4 + size;

    if (!U32(d, pos, &size) || pos + 4 + size > d.size() || !read(d, pos + 4, size, &files))
        return -1;

    pos += 4 + size;

    if (!U32(d, pos, &count) || pos + 4 + (size_t)count * 16 > d.size())
        return -1;

    size_t folderRows = pos + 4;
    size_t fileTable = folderRows + (size_t)count * 16 + 4;
    uint32_t fileCount = 0;
    std::vector<std::string> extensions;

    if (compact)
    {
        uint32_t listSize;

        if (!U32(d, fileTable - 4, &fileCount) || fileTable + (size_t)fileCount * 20 + 4 > d.size() ||
            !U32(d, fileTable + (size_t)fileCount * 20, &listSize) || fileTable + (size_t)fileCount * 20 + 4 + listSize > d.size())
            return -1;

        const char* list = (const char*)&d[fileTable + (size_t)fileCount * 20 + 4];
        std::string current;

        for (uint32_t i = 0; i < listSize; ++i)
        {
            if (list[i])
                current += list[i];
            else
            {
                extensions.push_back(current);
                current.clear();
            }
        }
    }

    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t name, first, n;
        U32(d, folderRows + i * 16 + 4, &name);
        U32(d, folderRows + i * 16 + 8, &first);
        U32(d, folderRows + i * 16 + 12, &n);

        if (folders.Full(name) != TABLE_FOLDER)
            continue;

        for (uint32_t f = first; f < first + n; ++f)
        {
            size_t row = fileTable + (size_t)f * 20;
            uint32_t fileName, unpacked;

            if (!U32(d, row, &fileName) || !U32(d, row + 12, &unpacked))
                return -1;

            std::string full = files.Full(fileName);

            if (compact && row + 20 <= d.size())
            {
                uint8_t ext = d[row + 19];
                full += ext < extensions.size() ? extensions[ext] : "";
            }

            if (full == TABLE_FILE)
                return unpacked;
        }
    }

    return 0;
}

static long long TableSize(const std::string& pamtPath)
{
    long long size = TableSize(pamtPath, true);

    if (size > 0)
        return size;

    long long old = TableSize(pamtPath, false);
    return old > 0 ? old : size;
}

// DMM 4.5 (the game's archive index is signed since game 2.04) changes no
// archive: its plugin serves the files of bin64\dmm\manifest.tsv, lines
// "file <game path> <file>". The table it serves, "" if none.
static std::string ServedTablePath(const std::string& root)
{
    std::vector<uint8_t> manifest;

    if (!ReadFile(root + "\\bin64\\dmm\\manifest.tsv", &manifest))
        return std::string();

    std::string text(manifest.begin(), manifest.end());
    std::string key = std::string("file\t") + TABLE_FOLDER + "/" + TABLE_FILE + "\t";
    size_t at = text.find(key);

    if (at == std::string::npos)
        return std::string();

    at += key.size();
    size_t end = text.find_first_of("\r\n", at);
    return text.substr(at, end == std::string::npos ? std::string::npos : end - at);
}

// DMM 4.5 merges every mod's new parts into the table, so its size says little:
// the table is the package's if it knows the characters' copies of the heads
// (a sample of them: a table without the copies has none). Names are plain in it.
static bool HasOwnHeads(const std::vector<uint8_t>& table, const char* dataFolder)
{
    FILE* f = NULL;

    if (fopen_s(&f, (std::string(dataFolder) + "\\private_heads.txt").c_str(), "r") != 0 || !f)
        return false;

    const char* start = (const char*)table.data();
    const char* end = start + table.size();
    char line[128];
    int checked = 0, index = 0;
    bool all = true;

    while (all && fgets(line, sizeof(line), f))
    {
        line[strcspn(line, "\r\n")] = 0;

        if (strlen(line) < 6 || index++ % 25 != 0)
            continue;

        for (char letter : { 'k', 'd', 'o' })
        {
            // The copies' names: tools/private_eyes.py, eyes.cpp's MarkOf.
            std::string name = line;

            if (name.compare(0, 3, "cd_") == 0)
                name[0] = 'z', name[1] = letter;
            else
                name[4] = letter;

            all = all && std::search(start, end, name.begin(), name.end()) != end;
            ++checked;
        }
    }

    fclose(f);
    return all && checked > 0;
}

// ---------------------------------------------------------------------------
// The package's game files and who serves them
// ---------------------------------------------------------------------------

struct PackageFile
{
    const char* path;       // the game's path
    const char* cost;       // what is lost when another mod's file is the one loaded
    bool barberOnly;
    bool rows;              // one of the appearance row files (checked row by row)
};

static const PackageFile PACKAGE_FILES[] = {
    { "character/descriptors/customizationmeta/meshparam_example_kliff.xml", "Kliff's option lists are that mod's: Character Creator's options are not there and Kliff is left alone", false, false },
    { "character/descriptors/customizationmeta/meshparam_example_damian.xml", "Damiane's option lists are that mod's: Character Creator's options are not there and Damiane is left alone", false, false },
    { "character/descriptors/customizationmeta/meshparam_example_oongka.xml", "Oongka's option lists are that mod's: Character Creator's options are not there and Oongka is left alone", false, false },
    { "character/descriptors/customizationmeta/customizationcolorpalette.xml", "colours may differ from the ones shown", false, false },
    { "character/descriptors/customizationmeta/customizationtexturepalette.xml", "tattoo, makeup and eye lists may differ from the ones shown", false, false },
    { "character/descriptors/customizationmeta/decorationparam_example.xml", "the barber tabs' sliders", true, true },
    { "character/descriptors/customizationmeta/decorationparam_player.xml", "the barber tabs' sliders", true, true },
    { "character/descriptors/customizationmeta/decorationparam_player_phw.xml", "the barber tabs' sliders", true, true },
    { "character/descriptors/characterpartdefinition.xml", "Hide underwear may not work", false, false },
    { "character/descriptors/characterdescription/phm_description_player_001.xml", "Hide underwear and a woman's weapon places may not work", false, false },
    { "character/descriptors/characterdescription/phm_description_player_kliff.xml", "Hide underwear and a woman's weapon places may not work", false, false },
    { "character/descriptors/characterdescription/phw_description_player_001.xml", "Hide underwear and a woman's weapon places may not work", false, false },
    { "character/descriptors/socketbonedata/1_pc/2_phw/phw_01.pab.sockets.xml", "a woman's weapon places may be off", false, false },
    { "character/descriptors/socketbonedata/1_pc/2_phw/phw_damian_01.pab.sockets.xml", "a woman's weapon places may be off", false, false },
    { "actionchart/bin__/upperaction/1_pc/1_phm/twohandsword_upper.paac", "a woman's dodge with a two-handed sword is the game's", false, false },
    { "ui/xml/texture/cd_item_icon.xml", "pictures in the barber's lists may be missing", true, false },
};

static bool g_barberRowsOk = true;

// A file by a path as DMM's manifest writes it (UTF-8: a Windows user name with other
// than English letters is in it, and such a path does not open as it stands).
static bool ReadServed(const std::string& path, std::vector<uint8_t>* out)
{
    wchar_t wide[1024];

    if (!MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide, 1024))
        return ReadFile(path, out);

    FILE* f = NULL;

    if (_wfopen_s(&f, wide, L"rb") != 0 || !f)
        return ReadFile(path, out);

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size <= 0 || size > 64 * 1024 * 1024)
    {
        fclose(f);
        return false;
    }

    out->resize((size_t)size);
    bool ok = fread(out->data(), 1, (size_t)size, f) == (size_t)size;
    fclose(f);
    return ok;
}

static std::string LowerOf(std::string s)
{
    for (char& c : s)
        c = (char)tolower((unsigned char)c);

    return s;
}

// The mod a served file belongs to: its folder under DMM's mods folder (not the whole
// path - logs are passed on, and paths hold people's names).
static std::string ModOf(const std::string& served)
{
    std::string lower = LowerOf(served);
    size_t at = lower.find("\\mods\\");

    if (at == std::string::npos)
        at = lower.find("/mods/");

    if (at == std::string::npos)
        return "another mod";

    size_t start = served.find_first_of("\\/", at + 1) + 1;
    size_t end = served.find_first_of("\\/", start);
    return served.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// A row file as the game will read it: its rows (comments left out), how many are the
// package's own (UIKey="cc..."), how many are in the form the game had before its
// 2026-11-13 update (no Parameter=: an outdated mod's - the game then makes no
// appearance values at all and its barber crashes).
static void CountRows(const std::string& text, int* rows, int* own, int* old)
{
    *rows = *own = *old = 0;
    size_t at = 0;

    while (at < text.size())
    {
        size_t comment = text.find("<!--", at), row = text.find("<ParamDesc ", at);

        if (row == std::string::npos)
            break;

        if (comment != std::string::npos && comment < row)
        {
            size_t close = text.find("-->", comment);

            if (close == std::string::npos)
                break;

            at = close + 3;
            continue;
        }

        size_t end = text.find('>', row);

        if (end == std::string::npos)
            break;

        std::string element = text.substr(row, end - row);
        ++*rows;
        *own += element.find("UIKey=\"cc") != std::string::npos;
        *old += element.find("Parameter=") == std::string::npos;
        at = end + 1;
    }
}

// DMM serves its own copy (bin64\\dmm\\files) of a file it merged from several mods - or
// only tidied (line ends). Whether that copy is the package's file all the same: compared,
// line ends aside, with the package's own, found next to the files DMM serves straight
// from the package's folder. 1 the same, 0 different (another mod's part is in it), -1
// the package's own was not found.
static int SameAsPackage(const std::string& manifest, const std::string& served, const char* path)
{
    // The package's folder: up to its archive group, from any file served out of it.
    std::string lower = LowerOf(manifest);
    size_t at = lower.find("character creator enhanced\\00");

    if (at == std::string::npos)
        return -1;

    size_t lineStart = manifest.rfind('\t', at);

    if (lineStart == std::string::npos)
        return -1;

    std::string folder = manifest.substr(lineStart + 1, at + strlen("character creator enhanced") - lineStart - 1);
    std::string relative = path;

    for (char& c : relative)
        if (c == '/')
            c = '\\';

    std::vector<uint8_t> own, theirs;
    bool found = false;

    for (int group = 0; group < 40 && !found; ++group)
    {
        char name[8];
        sprintf_s(name, "%04d", group);
        found = ReadServed(folder + "\\" + name + "\\" + relative, &own);
    }

    if (!found || !ReadServed(served, &theirs))
        return -1;

    own.erase(std::remove(own.begin(), own.end(), (uint8_t)'\r'), own.end());
    theirs.erase(std::remove(theirs.begin(), theirs.end(), (uint8_t)'\r'), theirs.end());
    return own == theirs ? 1 : 0;
}

void PackageFilesCheck()
{
    char exe[MAX_PATH] = "";
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    std::string root = exe;

    // <game>\bin64\<exe>
    for (int up = 0; up < 2; ++up)
    {
        size_t slash = root.find_last_of("\\/");

        if (slash != std::string::npos)
            root.erase(slash);
    }

    std::vector<uint8_t> manifest;

    if (!ReadFile(root + "\\bin64\\dmm\\manifest.tsv", &manifest))
    {
        Log("files: no DMM manifest (bin64\\dmm\\manifest.tsv) - which mod serves the package's files cannot be told");
        return;
    }

    std::string text(manifest.begin(), manifest.end());
    int checked = 0, foreign = 0, merged = 0, missing = 0;

    for (const PackageFile& file : PACKAGE_FILES)
    {
        if (file.barberOnly && !CC_BARBER)
            continue;

        ++checked;
        std::string key = std::string("file\t") + file.path + "\t";
        size_t at = text.find(key);

        if (at == std::string::npos)
        {
            ++missing;
            Log("files: %s is not served by DMM - is the whole package mounted? (%s)", file.path, file.cost);

            if (file.rows)
                g_barberRowsOk = false;

            continue;
        }

        at += key.size();
        size_t end = text.find_first_of("\r\n", at);
        std::string served = text.substr(at, end == std::string::npos ? std::string::npos : end - at);
        std::string lower = LowerOf(served);
        bool isMerged = lower.find("\\bin64\\dmm\\files\\") != std::string::npos || lower.find("/bin64/dmm/files/") != std::string::npos;
        bool ours = !isMerged && lower.find("character creator") != std::string::npos;
        const char* mergedAs = "DMM's merge of the package's with another mod's";

        // DMM's own copy: the package's file all the same, unless another mod's part is in it.
        if (isMerged)
        {
            int same = SameAsPackage(text, served, file.path);

            if (same == 1)
            {
                isMerged = false;
                ours = true;
            }
            else if (same < 0)
            {
                mergedAs = "DMM's own copy (merged with another mod's, or only tidied)";
            }
        }

        if (file.rows)
        {
            // Whoever serves it: the rows themselves say whether the tabs can work.
            std::vector<uint8_t> data;
            int rows = 0, own = 0, old = 0;

            // Not readable: nothing is told, and nothing switched off for it.
            if (!ReadServed(served, &data))
            {
                Log("files: %s could not be read where DMM serves it from - its rows are not checked", file.path);
                continue;
            }

            CountRows(std::string(data.begin(), data.end()), &rows, &own, &old);
            std::string who = isMerged ? std::string(mergedAs) : "another mod's (" + ModOf(served) + ")";

            if (old > 0)
            {
                g_barberRowsOk = false;
                Log("files: %s holds %d row(s) in the game's OLD form (%s) - a mod not updated for the game's 2026-11-13 update: the game makes no "
                    "appearance values with it and its barber crashes. Update or remove that mod. The barber tabs stay off.",
                    file.path, old, ours ? "the package's own?" : who.c_str());
            }
            else if (own == 0 || rows <= BARBER_SHAPE_ROW)
            {
                g_barberRowsOk = false;
                Log("files: %s is %s (%d rows, none of Character Creator's) - the barber tabs stay off", file.path,
                    who.c_str(), rows);
            }
            else if (!ours)
            {
                Log("files: %s is %s, with Character Creator's rows in it (%d rows)", file.path, who.c_str(), rows);
            }

            foreign += !ours && !isMerged;
            merged += isMerged;
            continue;
        }

        if (ours)
            continue;

        if (isMerged)
        {
            ++merged;
            Log("files: %s is %s", file.path, mergedAs);
        }
        else
        {
            ++foreign;
            Log("files: %s comes from another mod (%s) - %s", file.path, ModOf(served).c_str(), file.cost);
        }
    }

    if (!foreign && !merged && !missing)
        Log("files: all %d of the package's game files are served from the package", checked);
    else
        Log("files: of the package's %d game files, %d come from other mods, %d are DMM's merges, %d are not served", checked, foreign, merged,
            missing);
}

bool PackageBarberRowsOk()
{
    return g_barberRowsOk;
}

bool PartTableIsOurs(const char* gameFolder, const char* dataFolder, const uint32_t* sizes, int count)
{
    std::string root = gameFolder;
    std::vector<uint8_t> papgt;

    // Without the list or the expected sizes nothing can be told: the
    // package's own heads are used (as before this check).
    if (count <= 0 || !ReadFile(root + "\\meta\\0.papgt", &papgt))
    {
        Log("part table: could not be checked - using the characters' own heads");
        return true;
    }

    std::string servedPath = ServedTablePath(root);
    std::vector<uint8_t> servedTable;

    if (!servedPath.empty() && ReadFile(servedPath, &servedTable))
    {
        long long served = (long long)servedTable.size();
        bool ours = false;

        for (int i = 0; i < count; ++i)
            ours = ours || served == sizes[i];

        bool merged = !ours && HasOwnHeads(servedTable, dataFolder);
        Log("part table: DMM's plugin serves one of %lld bytes - %s", served,
            ours ? "the package's (or Female Armor Fit's)" : merged ? "the package's with other mods' parts added"
                 : "another mod's: the characters' own heads (and eye colour) are off");
        return ours || merged;
    }

    for (const std::string& group : Groups(papgt))
    {
        long long size = TableSize(root + "\\" + group + "\\0.pamt");

        if (size <= 0)
            continue;

        bool ours = false;

        for (int i = 0; i < count; ++i)
            ours = ours || size == sizes[i];

        Log("part table: the game loads the one in %s (%lld bytes) - %s", group.c_str(), size,
            ours ? "the package's (or Female Armor Fit's)" : "another mod's: the characters' own heads (and eye colour) are off");
        return ours;
    }

    Log("part table: not found in the archive groups - using the characters' own heads");
    return true;
}
