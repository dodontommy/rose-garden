Rose Garden @VERSION@

Cave's arcade shooters Ibara, Ibara Kuro Black Label and Pink Sweets: Ibara Sorekara, played from your own
arcade ROM sets.

This download contains no game data. You need your own dump of each arcade board you want to play.


HOW TO PLAY
-----------

1. Unzip this folder anywhere (no installer, no administrator rights).
2. Start RoseGarden.exe.
3. Give it a ROM set: the file MAME calls ibara.zip, ibarablk.zip or pinkswts.zip, as it is, or the folder it
   unpacks to. Choose it on the first screen, or drop it on the window.

One game's set is enough to start. Give the others theirs on the game select, which Games on the title menu opens.
Rose Garden checks every file and says which one is wrong if a set is incomplete or another version. Nothing is
written beside your ROM sets.

A short guide before your first game sets up the screen and the controls. Everything can be changed later under
Settings and Controls. Esc opens the pause menu in play; F11 switches between full screen and a window.


WITH RECOMPLAUNCHER
-------------------

Rose Garden is three games in one install. RecompLauncher lists each game with its own page: give each one its
ROM set in Easy Setup. Play on a game's page opens that game's title menu. Play on Rose Garden itself opens the
game select.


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
is built with: parts adapted from MAME (BSD 3-Clause), SDL 3 (zlib), SLJIT (BSD 2-Clause), miniz (MIT),
stb_truetype (MIT or public domain), the Noto fonts (SIL Open Font Licence) and Recomp Achievements with rcheevos
and cJSON. The Microsoft Visual C++ runtime files beside the program
(msvcp140*.dll, vcruntime140*.dll and the like) are Microsoft's, redistributed as Visual Studio allows.

https://github.com/dodontommy/rose-garden


THE LOG FILE
------------

Each start writes rose-garden.log in the data folder (above: %APPDATA%\RoseGarden on Windows,
~/.local/share/RoseGarden on Linux, ~/Library/Application Support/RoseGarden on a Mac), and keeps the start
before's as rose-garden.old.log. Attach it to a problem report: it holds no names, and nothing is ever sent
anywhere.
