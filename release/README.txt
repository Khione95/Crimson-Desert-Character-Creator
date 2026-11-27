Character Creator Enhanced - Anywhere 9.1.45 - Crimson Desert
by Khione

An in-game appearance editor for Kliff, Damiane and Oongka. Open it anywhere,
no barber needed, and see every change live.


INSTALL
-------
First remove the previous version:
  - uninstall the old "Character Creator" package in your mod manager
  - delete "Character Creator.asi" from <game>\bin64 if it is still there
  - remove "Female Animations.field.json" if you use it - the mod now switches
    gender itself

With DMM (recommended; DMM 4.5 or newer: older versions can't mount mods
for the game update of 2026-10-30)
  1. Import the downloaded zip in DMM as it is (don't unzip and re-zip it).
  2. Make sure all parts are enabled: "Character Creator Enhanced - Anywhere /
     Character Creator Enhanced" and the Equip All Armor module in the mod
     list, and "CharacterCreator" in the ASI plugins.
  3. Click Apply. DMM installs the game files, places CharacterCreator.asi in
     bin64 and sets up the ASI loader.
  4. Start the game, load a save and press F6.

Manual install (another mod manager, or no .asi support)
  1. Install the game files with your mod manager as usual: the "Character
     Creator Enhanced" folder inside "Character Creator Enhanced - Anywhere"
     holds the 0009, 0010 and 0012 folders ("Equip All Armor.json" is a DMM
     mod: every character can wear each other's armor).
  2. Install the Ultimate ASI Loader into <game>\bin64 if you do not have it
     yet (many mods use it, usually as winmm.dll).
  3. Copy "CharacterCreator.asi" from the "Character Creator Enhanced -
     Anywhere" folder into <game>\bin64.
  4. Start the game, load a save and press F6.

On its first start the plugin creates <game>\bin64\CharacterCreator with its
menu data and icons; your choices and the log are kept there too.


CONTROLS
--------
  F6 / F7 / F8      open the editor for Kliff / Damiane / Oongka
                    (the same key closes it and keeps the changes;
                    other keys can be set in <game>\bin64\CharacterCreator.ini,
                    made on the first start; DMM's ASI config can edit it)
  Tab / Shift+Tab   next / previous area
  1 - 0             jump to area 1 - 10
  Q / E or [ / ]   previous / next page of an area
  Arrows or WASD    choose; on sliders Up/Down picks a value, Left/Right changes it
  Shift             steps of 10 on sliders
  R                 camera: whole body / face (the character stands left of
                    the panel; the mouse turns the camera)
  G                 armor: the headgear off, then all armor off, then
                    everything on again (only while the editor is open)
  X                 reset the sliders on a Face or Body Shape page
  Shift+X           reset the character's whole look (Esc undoes it; gender
                    and race stay)
  Space / Enter     keep the changes and close
  Esc               cancel everything changed since the editor was opened

Changes show on the character at once and are saved automatically, one look
per character. The editor can be opened for a character who is not with you:
the changes are applied when they appear.


WHAT YOU CAN CHANGE
-------------------
  Gender, Race     male / female; Human, Orc, Dwarf, Goblin (after a restart)
                   Kliff can also be "Female (male animations)": a female body
                   with his own animations (crow wings, two-handed swords)
  Body             body shape, skin colour (with extra skin tones), skin shine
  Height           -20% to +20% (previewed live, exact after a restart)
  Head size        -20% to +20%, the same way
  Head             every head of the character's gender, from all races
  Face Details     mix features of a second head into the chosen one
  Face Shape       24 sliders: face and jaw width, cheekbones, chin, nose,
                   mouth and lips, eye spacing, height, size and depth,
                   brows, ears (on any head; only your character's face
                   changes, not NPCs'; a new head starts unsculpted; X resets
                   a Face or Body Shape page)
  Body Shape       22 sliders made from the game's own body types, for men
                   and women: weight and muscle for the whole body, chest or
                   bust (size, shape, sides), upper chest, shoulders, back,
                   upper arms, biceps, triceps, forearms, neck, waist, belly,
                   hips, glutes, thighs, quads, outer and inner thighs, calves
                   (clothes and armor follow; a few bodies in the list have no
                   shape to change)
  Hair             every style of every race and gender, colour, length, shine
  Beard            every beard, for everyone (with "None"), colour, length
  Eyebrow          colour, length
  Eyelashes        colour, opacity
  Makeup           lips, eyeliner, eyeshadow, blush, highlighter, contour
  Face / Body Tattoo   all of the game's (36 face, with freckles, and 66
                   body), colour, opacity, position, rotation, size
  Eye Colour       21 iris colours, iris tint, brightness and size, pupil size
  Scars            face and body: type, colour, opacity, position, size
  Paint & Dirt     face and body: type, colour, opacity, position, size
  Presets          10 slots for each race and gender, shared by the three
                   characters and with the Barber edition (see PRESETS)


PRESETS
-------
The Presets tab, the last one, has two pages:
  Load      shows a slot's whole look a moment after you stop on it; None
            takes it back to the look from before. Space keeps it, Esc
            cancels it with everything else.
  Save to   pick a slot, then press Space (or the editor's F key): your look
            is kept in that slot as the editor closes. Browsing the page saves
            nothing, nor does Esc.
Each race and gender has its own 10 slots, shared by Kliff, Damiane and
Oongka and with the Barber edition: a slot only loads for a character of that
race and gender. Gender and race are not part of a preset. The files are in
<game>\bin64\CharacterCreator\presets.


FEMALE ARMOR FIT (OPTIONAL, SEPARATE DOWNLOAD)
----------------------------------------------
Over 1000 male armor parts reshaped for a woman's body (bust, waist,
shoulders, arms and sleeves), used only while a woman wears them - men and
NPCs keep the original look. Import "Female Armor Fit" in DMM next to
Character Creator and apply. Don't combine it with mods that replace the
game's part table (e.g. Cloak Remover) or swap the same armor for women
(e.g. Female Armor Module). Made for the current game version: after a game
update, disable it until an updated version is out.


GOOD TO KNOW
------------
- Gender, race and height are applied when the game starts: choose them (in
  the main menu if you like), then restart the game - a reminder appears when
  you close the editor. Body, head and hair are switched to ones that fit
  automatically.
- Underwear (its own tab at the bottom) can be turned off, for each character.
  Other mods that change underwear are not needed for it.
- Height shows at once as a preview, but until you restart, arms and shoulders
  look off while moving. After the restart the character is built at that
  height and moves normally.
- Camera: in play and at the barber it frames every gender, race and height as
  it frames default Kliff, and follows the height slider at once. If another mod
  handles the camera's height, add CameraHeight = 0 under [Fixes] in
  <game>\bin64\CharacterCreator.ini and restart the game.
- Heads of other races were made for their own race's body, so some may not
  sit perfectly at the neck.
- Lip sync: a character played as the other gender keeps their own mouth
  movements in dialogue, matching what they say.
- Gliding: each character glides their own way whatever their gender (Kliff
  with the crow wings, Damiane with her glider, Oongka with his rocket). If
  another mod handles gliding, set Glide = 0 under [Fixes] in
  <game>\bin64\CharacterCreator.ini (added there on the next start; DMM's ASI
  config can edit it) and restart the game.
- Two-handed swords as a woman (Female, female animations): rolls move the
  whole body, and the sword sits in the right hand for Kliff's attacks and in
  the left for her own moves. Both are sevnupp's fixes (Female Longsword Fix,
  nexusmods.com/crimsondesert/mods/3477) - thank you! TwoHandGrip = 0 under
  [Fixes] switches the grip fix off (e.g. while using sevnupp's mod).
- Heeled boots as a woman: her feet stay on the ground. Her heel offsets are
  built again a moment after each load. The idea is AerowynX's, from Heroine of
  Pywel (nexusmods.com/crimsondesert/mods/3724) - thank you! HeelFix = 0 under
  [Fixes] switches it off.
- Eye colour changes at once: the face reloads with the new eyes in about a
  second (its makeup and skin colour drop away for a moment and come back).
  Each character has their own copy of the heads and eyes, so NPCs keep their
  own eye colour.
- After changing Body Shape the body can look a little unsteady while moving.
  Save and load that save again (no restart needed) and it is steady.
- A character the game has not given colours yet (Oongka early in the story,
  anyone who never visited a barber) gets them from the mod the first time you
  open the editor for them; colours and tattoos work a moment later. A barber
  visit does the same.
- The mod keeps each character's chosen look. Things you set in the mod win
  over the barber; things you never touched in the mod stay as the game has
  them.
- Your choices are kept in <game>\bin64\CharacterCreator: profile*.txt (looks),
  eyes*.txt (eye colours) and identity*.txt (gender, race and height). Delete them to
  go back to the game's own looks.
- Uninstalling: the game loads a save made with the mod, and its barber opens,
  without it. Saves remember body, head, hair, beard, tattoos and makeup by
  their number in the mod's lists, which are longer than the game's. To be
  safe, first set each of them to its first option in the editor: every list
  in the game has it. Then choose your look again at the game's own barber.
- CharacterCreator.asi disappeared or flagged as a virus? Your antivirus
  removed it by mistake - a plugin that hooks into the game looks suspicious
  to them. Restore it (Windows Security > Virus & threat protection >
  Protection history) and add exclusions for both the game folder
  (...\steamapps\common\Crimson Desert) and your DMM folder: DMM keeps its
  own copy of the .asi in its mods folder and copies it into the game on every
  Apply. (Windows Security > Virus & threat protection > Manage settings >
  Exclusions > Add an exclusion > Folder.)


OTHER MODS
----------
Character Creator replaces some of the game's own files, and the game takes
only one mod's version of a file. A mod that replaces the same file does not
work together with it:
- hair, face and "NPC hairs for the player" mods that replace the characters'
  option lists (meshparam_example_kliff / damian / oongka.xml). With theirs
  loaded, Character Creator's options are not there and it leaves that
  character alone;
- tattoo, makeup and colour mods that replace the texture or colour palette
  (customizationtexturepalette.xml, customizationcolorpalette.xml);
- cloak and weapon place mods that replace the player's description or part
  definition files (characterdescription\phm_description_player_*.xml,
  characterpartdefinition.xml): Hide underwear may stop working;
- combat animation mods that replace twohandsword_upper.paac: the women's
  two-handed sword dodge is theirs or this mod's, not both.
The log says which: its lines starting with "files:" name each of the mod's
files that comes from another mod, and "other plugin:" lists the other .asi
plugins in the game. Other plugins hooking the same game functions are fine:
the mod works on top of them (the log names them).
Keep one copy of the plugin only: delete older "Character Creator*.asi" files
from <game>\bin64.


PROBLEMS
--------
Please include <game>\bin64\CharacterCreator\CharacterCreator.log with a bug
report. To check whether the editor causes a crash, write "overlay" into a text
file called disable.txt in that folder (this switches the editor panel off).
If the game crashes a few seconds after a character appears (right after the
log says "head from the load, without its face shape - rebuilding it"), write
"faceshape" into disable.txt: the face shape fix (a quick head swap) is skipped.
If the game crashes while a save loads, write "prebuild" there: the look is
then fitted after the game has built the character, as before 9.1.39.


CREDITS
-------
  Slinky - CharacterCustomizationExtender, whose source and parameter map
           helped a lot
  MinHook by Tsuda Kageyu (see THIRD_PARTY.txt)
