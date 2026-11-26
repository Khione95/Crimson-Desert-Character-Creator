#pragma once

// The preview camera while the editor is open: the character stands left of
// the panel and R switches between the whole body and the face (the mouse
// still turns the camera).
//
// It uses the game's own camera settings (Accessibility: Camera Distance,
// Vertical and Horizontal Offset), changed in memory while the editor is open
// and put back when it closes. The player's settings file is never touched.

// The editor opened for a character (their gender picks the framing).
void CameraMenuOpened(int ch);
void CameraMenuClosed();

// Face <-> whole body.
void CameraToggleView();

// The camera's height on the character, in play and at the barber. The game
// keeps it per character name (<CharacterPivotHeight> of the camera presets,
// read at once): an entry for Damiane only, 0.875; without one it behaves as
// about 0.9. It does not follow the body, so a Kliff built as a small woman or
// at another height has it above their head. The value that frames every body
// as the game frames its own characters:
//
//   (a man 0.9, a woman Damiane's value) * body scale with the height / own scale
//
// The file stays as it is (other mods may replace it); the game gets entries
// for the others when it reads Damiane's, and they are kept up to date.
void CameraHeightInit();
void CameraHeightPoll();
