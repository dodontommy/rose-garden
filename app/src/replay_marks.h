// The marks along a replay's bar (ui_replay_bar.cpp) and on the replays page: the moments a replay's seek finds
// (replay_seek.h) that a player goes to: each stage's start, each boss's and mid-boss's coming, each life lost and each
// extend. Each knows the stage it is in, so it can be named ("Stage 3 boss").
#pragma once
#include <cstdint>
#include <vector>

namespace rg {

// The board's frames a second (App::kFrameRate: MAME's 60.024), for a replay's times.
constexpr double kReplayRate = 60.024;
// Left and right on the bar go by five seconds: the frames, rounded up so the time shown moves by five.
constexpr uint64_t kReplaySkip = 301;

enum class MarkKind : uint8_t { kStage, kBoss, kMidBoss, kLifeLost, kExtend };

struct ReplayMark {
  uint64_t frame = 0;  // seek(frame) shows it
  MarkKind kind = MarkKind::kStage;
  int stage = 1;  // the stage it is in, from 1
  bool operator==(const ReplayMark &) const = default;
};

// The marks of a replay's moments (replay_marks(), declared with ReplaySeek's Moment in replay_marks_of.h, so that this
// header, which the menus include, does not bring that name into files with a Moment of their own).

// The mark a press goes to from `at` (the frame the replay is at, or the place already asked for): the first after it,
// or (`dir` < 0) the last before it, passing over one just behind so that a second press goes on to the one before
// (as a player's chapter key does). -1: none that way.
int mark_from(const std::vector<ReplayMark> &marks, uint64_t at, int dir);

}  // namespace rg
