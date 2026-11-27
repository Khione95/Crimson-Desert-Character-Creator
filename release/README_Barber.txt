Character Creator Enhanced - Barber 9.1.45 - Crimson Desert
by Khione

Every option of Character Creator in the game's own barber screen, with the
game's own tabs, lists, sliders and preview, for Kliff, Damiane and Oongka.
Your choices are normal barber changes: the game keeps them in your save.
There is no extra menu and there are no hotkeys.

There are two editions; install one of them:
  - Barber (this one, recommended): changes are made at the game's barber.
  - Anywhere: an editor of its own opens anywhere with F6 / F7 / F8.
Every other part (gliding, two-handed swords, Equip All Armor) is the same.


INSTALL
-------
First remove the previous version:
  - uninstall the old "Character Creator" package (or the other edition) in
    your mod manager
  - delete "Character Creator.asi" from <game>\bin64 if it is still there

With DMM (recommended, DMM 4.5 or newer)
  1. Import the downloaded zip in DMM as it is (don't unzip and re-zip it).
  2. Make sure all parts are enabled: "Character Creator Enhanced - Barber /
     Character Creator Enhanced" and the Equip All Armor module in the mod
     list, and "CharacterCreator" in the ASI plugins.
  3. Click Apply. DMM installs the game files, places CharacterCreator.asi in
     bin64 and sets up the ASI loader.
  4. Start the game, load a save and visit a barber.

Manual install (another mod manager, or no .asi support)
  1. Install the game files with your mod manager as usual: the "Character
     Creator Enhanced" folder inside "Character Creator Enhanced - Barber"
     holds the 0009, 0010 and 0012 folders ("Equip All Armor.json" is a DMM
     mod: every character can wear each other's armor).
  2. Install the Ultimate ASI Loader into <game>\bin64 if you do not have it
     yet (many mods use it, usually as winmm.dll).
  3. Copy "CharacterCreator.asi" from the "Character Creator Enhanced -
     Barber" folder into <game>\bin64.
  4. Start the game, load a save and visit a barber.

On its first start the plugin creates <game>\bin64\CharacterCreator with its
data; the log is kept there too.


AT THE BARBER
-------------
  Gender and Race  male or female; Human, Orc, Dwarf or Goblin
  Head             every head of the character's gender, from all races;
                   Face Details (features of a second head mixed in);
                   Face Shape (24 sliders); face scars and paint
  Body             the bodies of the character's race and gender, skin colour,
                   skin sliders; Body Shape (22 sliders), Height and Head size;
                   body scars and paint
  Hair             every style of every race and gender, colour, lengths, shine,
                   hair tips and inner hair colours
  Beard            every beard for men, colour, length
  Eyebrows         colour, length, brow makeup
  Eyes             21 eye colours, iris and pupil sliders, eyelash colour
  Tattoos          all of the game's: 36 for the face (with freckles and beauty
                   marks) and 66 for the body; colour, opacity, position,
                   rotation, size
  Makeup           lips, eyeliner, eyeshadow with glitter, blush, highlighter
                   and contour, also the 44 styles the game hides at its barber
  Presets          10 slots for each race and gender, shared by the three
                   characters (see PRESETS)

G, the barber's Headgear On/Off (in English the key guide reads Headgear/Armor),
also hides the armor: press it once for the headgear off, again for all armor
off (to see the body), again for everything on. Only at the barber; your armor
is not changed.

Pictures in the lists are drawn from each option's own model on one mannequin.
The words of the new tabs are in English; the game's own stay in your language.


PRESETS
-------
The Presets tab, at the bottom, has two lists:
  Load      shows a slot's whole look on the barber at once, as any choice
            does; press Save to keep it. Back to none, the look from before.
  Save to   pick a slot and press Save: your look is kept in that slot as you
            leave the barber. Browsing the list saves nothing.
Each race and gender has its own 10 slots, shared by Kliff, Damiane and
Oongka and with the Anywhere edition: a slot only loads for a character of that
race and gender. Gender and race are not part of a preset. The files are in
<game>\bin64\CharacterCreator\presets.


GENDER AND RACE
---------------
The skeleton is chosen when the game starts, so these need a restart:
  1. Choose at the barber and press Save there.
  2. Save the game, then restart it and load that save.
  3. Press Save at the barber once more. Until then the barber and shop previews
     flash the old look for a moment, as they start from the look that is stored.
Body, head and beard are changed to ones that fit. A woman has the female
animations, gliding and two-handed sword fixes.

A save with no choice stored keeps the last one chosen. A save that has one
applies it at the next restart, as the game has already chosen the skeleton
when you load a save.


GOOD TO KNOW
------------
- Underwear (its own tab at the bottom) can be turned off, for each character. Other
  mods that change underwear are not needed for it.
- Height shows at once, in the preview too. Until you restart, arms and shoulders
  look off while moving; after the restart they are right.
- A new head can show dark patches on the skin until you press Save and restart:
  the skin is laid out for the head the character was built with.
- Eye colour: the face reloads with the new eyes in about a second. Its makeup
  and skin colour drop away for a moment and come back; that is normal.
- Face and Body Shape show a moment after you stop moving a slider. 50 is the
  head's or body's own shape; the slider goes from 0 to 100, not below zero.
- After changing Body Shape the body can look a little unsteady while moving.
  Save and load that save again (no restart needed) and it is steady.
- "Others" is greyed while a list is on its first option ("none"), as the game
  does for its own tabs.
- Camera: in play and at the barber it frames every gender, race and height as
  it frames default Kliff, and follows the height slider at once. If another mod
  handles the camera's height, set CameraHeight = 0 under [Fixes] in
  <game>\bin64\CharacterCreator.ini (made on the first start; DMM's ASI config
  can edit it) and restart the game.
- Heads of other races were made for their own race's body, so some may not sit
  perfectly at the neck.
- After a game update the new tabs switch off, and the barber keeps its own,
  until an updated version is out.
- Mods that replace the same game files don't work together with it: see
  OTHER MODS below.
- Gliding and two-handed swords: if another mod handles gliding, set Glide = 0
  under [Fixes] in <game>\bin64\CharacterCreator.ini and restart the game.
  TwoHandGrip = 0 there
  switches the two-handed grip fix off (sevnupp's Female Longsword Fix,
  nexusmods.com/crimsondesert/mods/3477 - thank you!).
- Heeled boots as a woman: her feet stay on the ground. Her heel offsets are
  built again a moment after each load. The idea is AerowynX's, from Heroine of
  Pywel (nexusmods.com/crimsondesert/mods/3724) - thank you! HeelFix = 0 under
  [Fixes] switches it off.
- Coming from the Anywhere edition: its look, gender, race and height are not used
  by this edition. Its files stay in <game>\bin64\CharacterCreator for when you go
  back.
- Uninstalling: the game loads a save made with the mod, and its barber opens,
  without it. Saves remember body, head, hair, beard, tattoos and makeup by their
  number in the mod's lists, which are longer than the game's. To be safe, first
  set each of them to its first option at the barber: every list in the game has
  it. Then choose your look again at the game's own barber. The new sliders'
  values stay in the save and should do nothing without the mod.
- CharacterCreator.asi disappeared or flagged as a virus? Your antivirus
  removed it by mistake - a plugin that hooks into the game looks suspicious
  to them. Restore it (Windows Security > Virus & threat protection >
  Protection history) and add exclusions for both the game folder
  (...\steamapps\common\Crimson Desert) and your DMM folder: DMM keeps its
  own copy of the .asi in its mods folder and copies it into the game on every
  Apply. (Windows Security > Virus & threat protection > Manage settings >
  Exclusions > Add an exclusion > Folder.)


FEMALE ARMOR FIT (OPTIONAL, SEPARATE DOWNLOAD)
----------------------------------------------
Over 1000 male armor parts reshaped for a woman's body (bust, waist, shoulders,
arms and sleeves), used only while a woman wears them - men and NPCs keep the
original look. Import "Female Armor Fit" in DMM next to Character Creator and
apply. Don't combine it with mods that replace the game's part table (e.g. Cloak
Remover) or swap the same armor for women (e.g. Female Armor Module). Made for the
current game version: after a game update, disable it until an updated version is
out.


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
- mods that replace decorationparam_*.xml or cd_item_icon.xml. The barber tabs
  switch off when the mod's rows are not the ones loaded. One such mod made
  before the game's 13 November 2026 update can make the game's barber
  crash: update or remove it;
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
report. If the game crashes a few seconds after a character appears (right
after the log says "head from the load, without its face shape - rebuilding
it"), write "faceshape" into a text file called disable.txt in that folder:
the face shape fix (a quick head swap) is skipped. Writing "barbertabs" there
gives you the game's own barber tabs again. If the game crashes while a save
loads, write "prebuild" there: the look is then fitted after the game has
built the character, as before 9.1.39 (a woman's beard may show for a moment).


CREDITS
-------
  Slinky - CharacterCustomizationExtender, whose source and parameter map
           helped a lot
  MinHook by Tsuda Kageyu (see THIRD_PARTY.txt)
