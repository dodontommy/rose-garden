Rose Garden @VERSION@

Cave's arcade shooters Ibara, Ibara Kuro Black Label and Pink Sweets: Ibara Sorekara, played from your own
arcade ROM sets. This version plays Ibara; the other two come in later releases (a set you give for one of them
now is kept for it).

This download contains no game data. You need your own dump of each arcade board you want to play.


HOW TO PLAY
-----------

1. Unzip this folder anywhere (no installer, no administrator rights).
2. Start RoseGarden.exe.
3. Give it your Ibara ROM set: the file MAME calls ibara.zip, as it is, or the folder it unpacks to.
   Choose it on the first screen, or drop it on the window.

The set must be the 2005 arcade version in MAME's format, with the files ibara_u4, u2, u23 and u24. Rose Garden
checks every file and says which one is wrong if the set is incomplete or another version. Nothing is written
beside your ROM set.

A short guide on the first start sets up the screen and the controls. Everything can be changed later under
Settings and Controls. Esc opens the pause menu in play; F11 switches between full screen and a window.


WITH RECOMPLAUNCHER
-------------------

Rose Garden is three games in one install. RecompLauncher lists each game with its own page: give each one its
ROM set in Easy Setup, and Play opens Rose Garden at that game's title menu.


WHERE YOUR FILES GO
-------------------

Rose Garden writes only to its data folder: settings.toml, and for each game its saves (scores and operator
settings), save states, replays, screenshots and the menu art it makes from your ROM set.

  - Started by RecompLauncher: the game's own data folder, which the launcher backs up.
  - Otherwise: %APPDATA%\RoseGarden (paste it into Explorer's address bar to open it).
  - Or wherever --data names (below).

It never writes to the folder this file is in, so it runs from a read-only place too.


COMMAND LINE
------------

  RoseGarden.exe [--play GAME] [--rom GAME=PATH]... [--game PATH] [--data FOLDER]

  --play GAME        open at that game's title menu: ibara, ibarablk or pinkswts
  --rom GAME=PATH    that game's ROM set, a zip or a folder (once for each game)
  --game PATH        a ROM set; the game is worked out from its files
  --data FOLDER      the one folder Rose Garden writes to

With no game named, Rose Garden opens on the game select.


LICENCES
--------

Rose Garden is under the BSD 3-Clause licence. The folder licences/ holds its licence and those of everything it
is built with: parts adapted from MAME (BSD 3-Clause), SDL 3 (zlib), miniz (MIT), stb_truetype (MIT or public
domain) and the Noto fonts (SIL Open Font Licence). The Microsoft Visual C++ runtime files beside the program
(msvcp140*.dll, vcruntime140*.dll and the like) are Microsoft's, redistributed as Visual Studio allows.

https://github.com/dodontommy/rose-garden
