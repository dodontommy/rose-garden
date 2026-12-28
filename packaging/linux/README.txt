Rose Garden @VERSION@ for Linux (x86_64)

Cave's arcade shooters Ibara, Ibara Kuro Black Label and Pink Sweets: Ibara Sorekara, played from your own
arcade ROM sets.

This download contains no game data. You need your own dump of each arcade board you want to play.


HOW TO PLAY
-----------

The same game comes two ways; take either:

  - The tarball (RoseGarden-@VERSION@-linux-x86_64.tar.gz): unpack it into a folder of its own anywhere, for
    example with  mkdir RoseGarden && tar -xzf RoseGarden-@VERSION@-linux-x86_64.tar.gz -C RoseGarden
    then start it from that folder:  ./RoseGarden
  - The AppImage (RoseGarden-@VERSION@-linux-x86_64.AppImage): one file to keep. Make it executable
    (chmod +x RoseGarden-@VERSION@-linux-x86_64.AppImage) and start it. Without FUSE, unpack it once with
    --appimage-extract and start squashfs-root/AppRun instead.

Then give it a ROM set: the file MAME calls ibara.zip, ibarablk.zip or pinkswts.zip, as it is, or the folder it
unpacks to. Choose it on the first screen, or drop it on the window.

One game's set is enough to start. Give the others theirs on the game select, which Games on the title menu opens.
Rose Garden checks every file and says which one is wrong if a set is incomplete or another version. Nothing is
written beside your ROM sets.

It needs nothing but the system's C library (glibc 2.35 or newer: Ubuntu 22.04, SteamOS 3 on a Steam Deck, and
anything newer) and runs on X11 or Wayland, with PipeWire, PulseAudio or ALSA for sound, all loaded from your system.
No root, no installer.

A short guide before your first game sets up the screen and the controls. Everything can be changed later under
Settings and Controls. Esc opens the pause menu in play; F11 switches between full screen and a window.


WITH RECOMPLAUNCHER
-------------------

Rose Garden is three games in one install. RecompLauncher installs the tarball or the AppImage (which it unpacks
into a plain folder) and lists each game with its own page: give each one its ROM set in Easy Setup. Play on a
game's page opens that game's title menu. Play on Rose Garden itself opens the game select.


WHERE YOUR FILES GO
-------------------

Rose Garden writes only to its data folder: settings.toml, and for each game its saves (scores and operator
settings), save states, replays, screenshots, clips, ghosts, challenges, the runs you share or open from the replay
board, and the menu and museum art it makes from your ROM set.

  - Started by RecompLauncher: the game's own data folder, which the launcher backs up.
  - Otherwise: $XDG_DATA_HOME/RoseGarden when XDG_DATA_HOME is set, else ~/.local/share/RoseGarden.
  - Or wherever --data names (below).

It never writes to the folder this file is in (nor inside the AppImage), so it runs from a read-only place too.


COMMAND LINE
------------

  ./RoseGarden [--play GAME] [--rom GAME=PATH]... [--game PATH] [--data FOLDER]

  --play GAME        open at that game's title menu: ibara, ibarablk or pinkswts
  --rom GAME=PATH    that game's ROM set, a zip or a folder (once for each game)
  --game PATH        a ROM set; the game is worked out from its files
  --data FOLDER      the one folder Rose Garden writes to

With no game named, Rose Garden opens on the game select. The AppImage takes the same options.


LICENCES
--------

Rose Garden is under the BSD 3-Clause licence. The folder licences/ holds its licence and those of everything it
is built with: parts adapted from MAME (BSD 3-Clause), SDL 3 (zlib), SLJIT (BSD 2-Clause), miniz (MIT),
stb_truetype (MIT or public domain), the Noto fonts (SIL Open Font Licence), Recomp Achievements with rcheevos and
cJSON, and the clips' encoders libvpx (BSD 3-Clause, with Google's patent grant) and libopus (BSD 3-Clause). GCC's
C++ runtime (libstdc++ and libgcc, GPL 3 with the GCC Runtime Library Exception, which leaves the program under its
own licence) is inside the program too: licences/GCC-runtime.txt. The AppImage's own start-up part, the AppImage runtime (MIT, with musl, libfuse, squashfuse, zstd and zlib inside it), is
in licences/AppImage-runtime.txt. The update check and the replay board use your system's libcurl.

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

Each start writes rose-garden.log in the data folder (above), and keeps the start before's as rose-garden.old.log.
Attach it to a problem report: it holds no names, and Rose Garden never sends it anywhere.
