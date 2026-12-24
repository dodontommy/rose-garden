// What the program around the board costs, part by part (the light-frame task; findings.md, "The program around the
// board"): the loop thread's time on a processor (thread_cpu_ns, pacing.h) in each part of the loop, the calls it made
// to the renderer (render_count.h) and the memory it took from the heap (operator new, counted on the loop's thread
// only). Off, a part costs a branch; on (the self-test's measure), two reads of the thread's clock.
#pragma once
#include <array>
#include <cstdint>

namespace rg {

// The heap allocations (operator new) made so far on threads that count them (count_allocations_here: the loop's).
uint64_t allocations();
// Of those, the ones made inside the renderer's calls (render_count.h: Inside).
uint64_t renderer_allocations();
void count_allocations_here();

// Whether the heap allocations made inside the renderer's calls are the renderer's own, and left out of the program's.
// On Apple's systems SDL's Metal driver and the system under it are partly C++ and take the program's operator new
// (about 19 a frame on the owner's Mac, 13 in the upload and 6 in present). Elsewhere the renderer's code does not
// (Direct3D, OpenGL and SDL's software renderer measured 0.1 to 0.5 a frame outside the board, all told): an
// allocation there is counted as the program's, where it would be caught.
#ifdef __APPLE__
inline constexpr bool kRendererAllocs = true;
#else
inline constexpr bool kRendererAllocs = false;
#endif

class LoopCost {
 public:
  enum Part : int {
    kEvents,        // events read, pads polled
    kInput,         // the controls given to the board, the frame's presses
    kBoard,         // the board's frames
    kAhead,         // run-ahead's frames, quick save and load
    kRankStory,     // the rank story's look at the frame
    kGadgetRead,    // the gadgets' look at the frame
    kAchievements,  // the achievements' look at the frame
    kRecord,        // the replay being recorded
    kSound,         // the frame's sound taken and queued
    kUpload,        // the board's picture turned upright and uploaded
    kScreen,        // the screen: side panels, the picture scaled and filtered
    kGadgets,       // the gadgets beside it, and their words
    kMarks,         // the marks over play
    kMenus,         // the menus (their state and their drawing)
    kPresent,       // the canvas onto the window, presented
    kGadgetScreen,  // the gadgets' own screen
    kWait,          // waiting for the next frame or for input (asleep costs nothing; spinning does)
    kSelftest,      // the self-test's own work (not the program's)
    kCount
  };
  static const char *name(Part p);

  struct Counts {
    uint64_t calls = 0, made = 0, uploads = 0, targets = 0, allocs = 0;
    uint64_t renderer_allocs = 0;  // of allocs, those made inside the renderer's calls
    Counts &operator+=(const Counts &o);
    // The program's own allocations: all of them, less the renderer's where they are its own (kRendererAllocs).
    uint64_t program_allocs() const { return kRendererAllocs ? allocs - renderer_allocs : allocs; }
  };
  static Counts counts_now();

  // Sums since reset().
  struct Sum {
    uint64_t loops = 0, draws = 0, frames = 0;
    uint64_t loop_ns = 0;  // the loops' whole time on the processor, waits included
    std::array<uint64_t, kCount> ns{};
    std::array<Counts, kCount> part_counts{};
    Counts all;  // over whole loops
    // The most in one loop that drew.
    uint64_t most_calls = 0, most_made = 0, most_uploads = 0, most_allocs = 0;
  };

  bool on() const { return on_; }
  void start();  // reset and on
  void stop() { on_ = false; }
  const Sum &sum() const { return sum_; }

  // Around one turn of the loop.
  void loop_begin();
  void loop_end(bool drew, int frames);

  // Around one part (not nested in another).
  class Scope {
   public:
    Scope(LoopCost *c, Part p);
    ~Scope();
    Scope(const Scope &) = delete;
    Scope &operator=(const Scope &) = delete;

   private:
    LoopCost *c_;
    Part p_;
    uint64_t t0_ = 0;
    Counts n0_;
  };
  Scope part(Part p) { return Scope(on_ ? this : nullptr, p); }

 private:
  bool on_ = false;
  bool in_loop_ = false;
  uint64_t loop_t0_ = 0;
  Counts loop_n0_;
  Sum sum_;
};

}  // namespace rg
