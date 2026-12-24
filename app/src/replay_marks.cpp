// The marks along a replay's bar (replay_marks.h).
#include "replay_marks_of.h"

namespace rg {

namespace {

// A stage's boss's core: 100,000 in all three games' first stages; mid-bosses' are worth less (findings.md).
constexpr int kStageBossScore = 100000;
// A press back from within this many frames after a mark goes on to the one before it (a second and a half).
constexpr uint64_t kBackPast = 90;
// A press on from within this many frames before a mark passes over it (half a second: it is where the replay is).
constexpr uint64_t kOnPast = 30;

}  // namespace

std::vector<ReplayMark> replay_marks(const std::vector<Moment> &moments) {
  std::vector<ReplayMark> out;
  int stage = 1;
  for (const Moment &m : moments) {
    switch (m.kind) {
      case MomentKind::kCredit:
        stage = 1;
        out.push_back({m.frame, MarkKind::kStage, stage});
        break;
      case MomentKind::kStage:
        stage = m.value > 0 ? m.value : stage + 1;
        out.push_back({m.frame, MarkKind::kStage, stage});
        break;
      case MomentKind::kBoss:
        out.push_back({m.frame, m.value >= kStageBossScore ? MarkKind::kBoss : MarkKind::kMidBoss, stage});
        break;
      case MomentKind::kLifeLost: out.push_back({m.frame, MarkKind::kLifeLost, stage}); break;
      case MomentKind::kExtend: out.push_back({m.frame, MarkKind::kExtend, stage}); break;
      default: break;
    }
  }
  return out;
}

int mark_from(const std::vector<ReplayMark> &marks, uint64_t at, int dir) {
  if (dir > 0) {
    for (size_t i = 0; i < marks.size(); ++i)
      if (marks[i].frame > at + kOnPast) return static_cast<int>(i);
    return -1;
  }
  for (size_t i = marks.size(); i-- > 0;)
    if (marks[i].frame + kBackPast < at) return static_cast<int>(i);
  return -1;
}

}  // namespace rg
