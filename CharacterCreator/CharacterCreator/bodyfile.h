#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

// Body Shape written into the character's own copy of the body's shape file
// (.pabc), the one DMM serves from the package's folder. The game's
// animations follow a shape as it reads it from its file; sizes and places
// written into the loaded shape in memory afterwards bobbed in play (the body
// after moving and stopping, the head), also after a restart. Baked into the
// file the body stays steady (in game, 2026-11-02). The files are baked as the
// game starts (faceshape.cpp BodyShapeStart), and again when the values change
// (a save with others loaded) for the copies the game reads after: switching
// the body away and back to make the game read a file again flickered, and the
// barber's copy still showed the old shape (the character in the world holds
// the same file). The file is written the way the game's own body types are
// (tools/body_bake.py does the same in Python).

// Each file CC writes is stamped: the mark bone's place moved along x and y
// by up to 20 steps each (within the tolerance its copies are found with), so
// a copy in memory tells which file it was read from. 0: the package's own
// file. A stamp is used once a session: a copy not yet found may still hold one.
static const float BODY_STAMP_STEP = 1e-5f;
static const int BODY_STAMP_SIDE = 21;
static const int BODY_STAMPS = BODY_STAMP_SIDE * BODY_STAMP_SIDE - 1;

// A slider's change of a bone at one end (tools/body_sliders.py).
struct BodyMove
{
    uint8_t slider;
    uint8_t end;        // 0: at +100, 1: at -100
    uint32_t bone;
    float pos[3];       // added to its local position (the parent's frame), metres
    float scale[3];     // log of the factor on its own size, along its axes
    float turn[3];      // rotation vector in its own frame (column form), radians
};

struct BodyPrint
{
    int gender;
    float tag[3];       // BODY_TAG_BONE's position, unmarked
    int records;
    const char* path;   // under character/binary/skeletonvariation/, the game's own
};

// A skeleton's sliders and bones (faceshape_data.inc): bones parents first.
struct BodySkeleton
{
    const BodyMove* moves;
    size_t moveCount;
    const uint32_t (*parents)[2];   // bone hash, parent hash (0: none)
    const float (*rest)[16];        // each bone's world on the skeleton's rest
    size_t bones;
    uint32_t markBone;              // never moved: CC finds its copies by it
};

// Reads DMM's list of the files it serves (bin64\dmm\manifest.tsv): the shape
// files and the prefabs (headspare.h); the originals are kept in <data folder>\shapes.
void BodyFileInit(const char* gameFolder, const char* dataFolder);

// Whether DMM serves this game path from a file CC can write.
bool BodyFileServed(const char* gamePath);

// A file DMM serves (shape files, prefabs) read, or written over in place.
bool ServedRead(const char* gamePath, std::vector<uint8_t>* data);
bool ServedWrite(const char* gamePath, const std::vector<uint8_t>& data);

// Writes the file for these slider values with this stamp (all 0 and stamp 0:
// the original again). 1: written, 0: already so, -1: not possible (not
// served, unreadable, unknown layout).
int BodyFileWrite(const char* gamePath, const BodySkeleton& skeleton, const int8_t* values, int sliderCount, int stamp);
