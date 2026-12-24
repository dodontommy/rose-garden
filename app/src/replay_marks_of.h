// A replay's marks (replay_marks.h) from the moments its seek finds (replay_seek.h).
#pragma once
#include <vector>

#include "replay_marks.h"
#include "replay_seek.h"

namespace rg {

// The marks of these moments, in frame order. A boss's coming whose core is worth less than a stage's boss's (100,000:
// findings.md, "Seeking in a replay") is a mid-boss's.
std::vector<ReplayMark> replay_marks(const std::vector<Moment> &moments);

}  // namespace rg
