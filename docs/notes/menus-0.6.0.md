# The menus of 0.6.0

The owner, 2026-12-28: the menus have become huge; a simple regrouping. Approved from pictures the same day.

- Title: Play, Practice, Replays, Collection, Settings, Quit. Back goes to the game select (the Games entry is gone).
- Replays: tabs Yours (`Page::kReplays`), Top scores, Newest, Enter a code (`Page::kBoard`, tabs 0 to 2). The two are
  still pages of their own; a tab swaps the page on top (`Ui::set_runs_tab`). The board is asked from its own tabs on.
  Share, Save as a ghost, The rank's story and Delete are a list over the page on Nav::kAlt.
- Collection: tabs Pictures, Music (`Page::kMuseum`'s rooms), Records (`Page::kRecords`), `Ui::set_collection_tab`.
  `Ui::shelf_game` is the game shown: the one at hand, or another whose ROM set is remembered (Nav::kAlt). The other's
  set is read on a thread (`App::museum_tick`). The best credit's rank is offered for the game at hand alone: it is
  told by playing the replay on that game's board.
- Settings: the seldom used rows behind More, the last row (`behind_more` in `ui.cpp`).
- The pause menus have no Controls entry: it is a page of Settings.

Not taken: one museum on the game select (a player who comes through a launcher's tile never sees that page), and the
same ten entries in smaller letters (as many to read, and harder to on a handheld).
