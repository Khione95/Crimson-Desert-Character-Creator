#pragma once

// A new eye colour without another face. The game reads a character's eye
// files again only once no head wears them; the head used to go to another
// head for a second. Each character's head list has hidden spares, one per
// kind of head record (tools/eye_spares.py): the one of the worn head's kind is
// made that head, with a second copy of its eyes (its prefab and face shape
// written, the files DMM serves), before the head goes to it and back - the
// same face, the eyes read anew.

// Reads eye_spares.txt from the data folder (after BodyFileInit).
void HeadSpareInit(const char* dataFolder);

// The spare of head option `head`'s kind made that head (writing its files
// if needed: not on the game's thread); its option, or -1 (no spare, a head
// without a copy of its own, another mod's part table loaded, the spare in use
// with another head, or its files a size the game did not start with). `use`:
// it is switched to now, and kept for this head a moment.
int HeadSpare(int ch, int head, bool use);

// The spare already made head option `head` (HeadSpare), for a switch now:
// no file is written. -1 if none is.
int HeadSpareReady(int ch, int head);

bool HeadSpareIs(int ch, int option);

// The head option a spare was last made, or -1.
int HeadSpareHead(int ch, int option);
