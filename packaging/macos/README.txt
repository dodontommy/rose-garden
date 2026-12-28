Rose Garden @VERSION@ for macOS

Cave's arcade shooters Ibara, Ibara Kuro Black Label and Pink Sweets: Ibara Sorekara, played from your own
arcade ROM sets.

This download contains no game data. You need your own dump of each arcade board you want to play.


HOW TO PLAY
-----------

1. Unzip the download (double-click it). Keep RoseGarden.app where you like: in Applications, or in this folder.
   The file you took is made for your Mac: -macos-arm64.zip for Apple Silicon (M1 and newer), -macos-x64.zip for
   an Intel Mac. It needs macOS 13 Ventura or newer.
2. Open RoseGarden.app.

   The first time, macOS may say it cannot check the app for malicious software. Rose Garden is signed but not
   notarized by Apple, so do this once:
     - Control-click (or right-click) RoseGarden.app and choose Open, then Open again in the box that asks.
     - On macOS 15 Sequoia and newer, if no Open is offered: try to open the app once, then go to System Settings,
       Privacy & Security, and click Open Anyway beside "RoseGarden.app was blocked".
   After that it opens like any app. Started by RecompLauncher, it needs none of this.

3. Give it a ROM set: the file MAME calls ibara.zip, ibarablk.zip or pinkswts.zip, as it is, or the folder it
   unpacks to. Choose it on the first screen, or drop it on the window.

One game's set is enough to start. Give the others theirs on the game select, which Games on the title menu opens.
Rose Garden checks every file and says which one is wrong if a set is incomplete or another version. Nothing is
written beside your ROM sets.

A short guide before your first game sets up the screen and the controls. Everything can be changed later under
Settings and Controls. Esc opens the pause menu in play; Option+Return (or fn+F11) switches between full screen and
a window. Any controller macOS knows works: Xbox, PlayStation, Switch Pro and MFi pads.


WITH RECOMPLAUNCHER
-------------------

Rose Garden is three games in one install. RecompLauncher installs the zip made for your Mac and lists each game
with its own page: give each one its ROM set in Easy Setup. Play on a game's page opens that game's title menu.
Play on Rose Garden itself opens the game select.


WHERE YOUR FILES GO
-------------------

Rose Garden writes only to its data folder: settings.toml, and for each game its saves (scores and operator
settings), save states, replays, screenshots, clips, ghosts, challenges, the runs you share or open from the replay
board, and the menu and museum art it makes from your ROM set.

  - Started by RecompLauncher: the game's own data folder, which the launcher backs up.
  - Otherwise: ~/Library/Application Support/RoseGarden (in Finder: Go, Go to Folder, and paste it).
  - Or wherever --data names (below).

It never writes inside RoseGarden.app or beside it, so it runs from a read-only place too.


COMMAND LINE
------------

  RoseGarden.app/Contents/MacOS/RoseGarden [--play GAME] [--rom GAME=PATH]... [--game PATH] [--data FOLDER]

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
and cJSON. Everything else it uses is part of macOS, the clips' encoders (VideoToolbox, AudioToolbox) and libcurl
among them.

https://github.com/dodontommy/rose-garden


WHAT GOES OVER THE NETWORK
--------------------------

Only two things, and only at the times said here:

  - The update check: once at each start, and when you choose Check for updates now, one request to GitHub for
    the newest release. Nothing is downloaded. Settings, System turns it off; started by RecompLauncher, it is
    not made (the launcher handles updates).
  - The replay board, only when you turn to the shared runs (Replays), share a run or remove one of yours. Each
    time it first asks GitHub for the board's address. Opening asks the board for its lists or a run, carrying
    only the program's name and version. Sharing sends what the Share page lists before you say yes: every
    button press of the run from power-on; the board's clock at power-on, which is the date and time, to the
    second, that the game was started on your computer; the board's memory at power-on (the game's settings and
    its score table, initials and all); the score and stage; the name you choose and the program's version. No
    file name, folder or name of your computer. Anyone can watch a shared run. Remove it from the replays page:
    that sends the run's code and the key kept for it in your data folder.

Achievements and scores go only to RecompLauncher, when it started the game.


THE LOG FILE
------------

Each start writes rose-garden.log in the data folder (above: ~/Library/Application Support/RoseGarden), and keeps
the start before's as rose-garden.old.log. Attach it to a problem report: it holds no names, and Rose Garden never
sends it anywhere.
