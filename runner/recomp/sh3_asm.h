// A few lines of SH-3 assembly for ibara-recomp-check's own programs (written_over.cpp, every_form.cpp): opcodes,
// labels, branches, and literal pools placed where the program says (pool()) or after the code (finish()). No ROM
// bytes: every program is made here, from opcodes written out.
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

namespace ibara::recomp {

class Asm {
 public:
  explicit Asm(uint32_t base) : base_(base) {}
  int label() {
    labels_.push_back(-1);
    return static_cast<int>(labels_.size() - 1);
  }
  void bind(int l) { labels_[static_cast<size_t>(l)] = static_cast<int>(code_.size()); }
  void op(uint16_t o) { code_.push_back(o); }
  // BRA, BSR (12-bit displacement), BT, BF, BT/S, BF/S (8-bit) to a label.
  void bra(int l) { branch(0xA000, l); }
  void bsr(int l) { branch(0xB000, l); }
  void bt(int l) { branch(0x8900, l); }
  void bf(int l) { branch(0x8B00, l); }
  void bts(int l) { branch(0x8D00, l); }
  void bfs(int l) { branch(0x8F00, l); }
  // MOV.L @(disp,PC),Rn of a constant, of a label's address, or of `add` + one label's address less another's;
  // MOV.W @(disp,PC),Rn of a constant; MOVA @(disp,PC),R0 of a longword holding a constant.
  void movl(int n, uint32_t value) { lit(op_n(0xD000, n), value, -1, -1, true); }
  void movl_label(int n, int l) { lit(op_n(0xD000, n), 0, l, -1, true); }
  void movl_diff(int n, int l, int from, uint32_t add) { lit(op_n(0xD000, n), add, l, from, true); }
  void movw(int n, uint16_t value) { lit(op_n(0x9000, n), value, -1, -1, false); }
  void mova(uint32_t value) { lit(0xC700, value, -1, -1, true); }
  uint32_t address(int l) const { return base_ + 2 * static_cast<uint32_t>(labels_[static_cast<size_t>(l)]); }
  // Where the next instruction goes.
  uint32_t here() const { return base_ + 2 * static_cast<uint32_t>(code_.size()); }

  // The literals asked for since the last pool, placed here (after an instruction that does not fall through: a
  // branch and its delay slot). Each is within reach of its instruction as long as a pool follows every kilobyte or
  // so of code (half that for MOV.W).
  void pool() {
    if (code_.size() % 2) op(0x0009);  // longwords aligned
    for (const Lit &l : lits_) {
      const uint32_t insn = base_ + 2 * static_cast<uint32_t>(l.at);
      const uint32_t at = here();
      if (l.longword) {
        code_.push_back(0);
        code_.push_back(0);
        values_.push_back({at, l});
        code_[l.at] = static_cast<uint16_t>(code_[l.at] | ((at - ((insn + 4) & ~3u)) / 4));
      } else {
        code_.push_back(0);
        code_.push_back(0x0009);  // keeps the pool's longwords aligned
        values_.push_back({at, l});
        code_[l.at] = static_cast<uint16_t>(code_[l.at] | ((at - insn - 4) / 2));
      }
    }
    lits_.clear();
  }

  // The program's bytes (big-endian), the last literals placed after the code.
  std::vector<uint8_t> finish() {
    pool();
    for (const Fix &f : branches_) {
      const auto at = static_cast<int32_t>(f.at), to = labels_[static_cast<size_t>(f.label)];
      const int32_t d = to - at - 2;
      code_[f.at] = static_cast<uint16_t>(f.kind | (f.kind >= 0xA000 ? (d & 0xfff) : (d & 0xff)));
    }
    for (const auto &[at, l] : values_) {
      uint32_t v = l.value;
      if (l.label >= 0) v += address(l.label);
      if (l.from >= 0) v -= address(l.from);
      const size_t i = (at - base_) / 2;
      if (l.longword) {
        code_[i] = static_cast<uint16_t>(v >> 16);
        code_[i + 1] = static_cast<uint16_t>(v);
      } else {
        code_[i] = static_cast<uint16_t>(v);
      }
    }
    std::vector<uint8_t> bytes;
    for (uint16_t o : code_) {
      bytes.push_back(static_cast<uint8_t>(o >> 8));
      bytes.push_back(static_cast<uint8_t>(o));
    }
    return bytes;
  }

 private:
  struct Fix {
    size_t at;
    uint16_t kind;
    int label;
  };
  struct Lit {
    size_t at;
    uint32_t value;
    int label, from;
    bool longword;
  };
  static uint16_t op_n(uint16_t o, int n) { return static_cast<uint16_t>(o | (n << 8)); }
  void branch(uint16_t kind, int l) {
    branches_.push_back({code_.size(), kind, l});
    op(kind);
  }
  void lit(uint16_t o, uint32_t value, int label, int from, bool longword) {
    lits_.push_back({code_.size(), value, label, from, longword});
    op(o);
  }

  uint32_t base_;
  std::vector<uint16_t> code_;
  std::vector<int> labels_;
  std::vector<Fix> branches_;
  std::vector<Lit> lits_;
  std::vector<std::pair<uint32_t, Lit>> values_;  // each literal's place, filled in by finish()
};

}  // namespace ibara::recomp
