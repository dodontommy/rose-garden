// The calls the program makes to SDL's renderer, counted where they are made (the light-frame task; findings.md,
// "The program around the board"). This header is put before every C++ source of the program by the build
// (app/CMakeLists.txt: -include / /FI), after SDL's own header, so each drawing call, texture made, picture uploaded and
// render target set is counted with nothing written at the call: a call added anywhere later is counted too.
// LoopCost (loop_cost.h) reads the counts once a loop; the self-test's light-frame step holds them to a limit.
//
// Each wrapper is the call itself with a relaxed increment before it: the same arguments, the same result, the same
// order. A function-like macro is not expanded again inside its own expansion, so the SDL function is called as is.
//
// Each is also marked as inside the renderer while it runs (Inside, a temporary that lives until the call has
// returned), and so is SDL_RenderPresent: the heap allocations made there are the renderer's own (on a Mac, the C++ of
// SDL's Metal driver and of the system, about 13 a frame in the upload and 6 in present), told apart from the
// program's (loop_cost.h: kRendererAllocs).
#pragma once
#ifdef __cplusplus
#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>

namespace rg::render_count {

inline std::atomic<uint64_t> calls{0};    // drawing calls: clears, points, lines, rectangles, textures, geometry
inline std::atomic<uint64_t> made{0};     // textures made
inline std::atomic<uint64_t> uploads{0};  // pixels sent to a texture: SDL_UpdateTexture and the like, a lock
inline std::atomic<uint64_t> targets{0};  // render targets set

inline void call() { calls.fetch_add(1, std::memory_order_relaxed); }
inline void make() { made.fetch_add(1, std::memory_order_relaxed); }
inline void upload() { uploads.fetch_add(1, std::memory_order_relaxed); }
inline void target() { targets.fetch_add(1, std::memory_order_relaxed); }

// How deep this thread is in the renderer's calls (0: in the program's own code).
inline thread_local int inside = 0;
struct Inside {
  Inside() { ++inside; }
  ~Inside() { --inside; }
  Inside(const Inside &) = delete;
  Inside &operator=(const Inside &) = delete;
};

}  // namespace rg::render_count

#define SDL_RenderClear(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderClear(__VA_ARGS__))
#define SDL_RenderPoint(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderPoint(__VA_ARGS__))
#define SDL_RenderPoints(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderPoints(__VA_ARGS__))
#define SDL_RenderLine(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderLine(__VA_ARGS__))
#define SDL_RenderLines(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderLines(__VA_ARGS__))
#define SDL_RenderRect(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderRect(__VA_ARGS__))
#define SDL_RenderRects(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderRects(__VA_ARGS__))
#define SDL_RenderFillRect(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderFillRect(__VA_ARGS__))
#define SDL_RenderFillRects(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderFillRects(__VA_ARGS__))
#define SDL_RenderTexture(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderTexture(__VA_ARGS__))
#define SDL_RenderTextureRotated(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderTextureRotated(__VA_ARGS__))
#define SDL_RenderTextureAffine(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderTextureAffine(__VA_ARGS__))
#define SDL_RenderTextureTiled(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderTextureTiled(__VA_ARGS__))
#define SDL_RenderTexture9Grid(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderTexture9Grid(__VA_ARGS__))
#define SDL_RenderTexture9GridTiled(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderTexture9GridTiled(__VA_ARGS__))
#define SDL_RenderGeometry(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderGeometry(__VA_ARGS__))
#define SDL_RenderGeometryRaw(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderGeometryRaw(__VA_ARGS__))
#define SDL_RenderDebugText(...) (::rg::render_count::call(), ::rg::render_count::Inside(), SDL_RenderDebugText(__VA_ARGS__))
#define SDL_CreateTexture(...) (::rg::render_count::make(), ::rg::render_count::Inside(), SDL_CreateTexture(__VA_ARGS__))
#define SDL_CreateTextureFromSurface(...) (::rg::render_count::make(), ::rg::render_count::Inside(), SDL_CreateTextureFromSurface(__VA_ARGS__))
#define SDL_CreateTextureWithProperties(...) (::rg::render_count::make(), ::rg::render_count::Inside(), SDL_CreateTextureWithProperties(__VA_ARGS__))
#define SDL_UpdateTexture(...) (::rg::render_count::upload(), ::rg::render_count::Inside(), SDL_UpdateTexture(__VA_ARGS__))
#define SDL_UpdateYUVTexture(...) (::rg::render_count::upload(), ::rg::render_count::Inside(), SDL_UpdateYUVTexture(__VA_ARGS__))
#define SDL_UpdateNVTexture(...) (::rg::render_count::upload(), ::rg::render_count::Inside(), SDL_UpdateNVTexture(__VA_ARGS__))
#define SDL_LockTexture(...) (::rg::render_count::upload(), ::rg::render_count::Inside(), SDL_LockTexture(__VA_ARGS__))
#define SDL_LockTextureToSurface(...) (::rg::render_count::upload(), ::rg::render_count::Inside(), SDL_LockTextureToSurface(__VA_ARGS__))
#define SDL_SetRenderTarget(...) (::rg::render_count::target(), ::rg::render_count::Inside(), SDL_SetRenderTarget(__VA_ARGS__))
// Not counted, but the renderer's work all the same: a locked texture's pixels sent, the batch flushed, presented.
#define SDL_UnlockTexture(...) (::rg::render_count::Inside(), SDL_UnlockTexture(__VA_ARGS__))
#define SDL_FlushRenderer(...) (::rg::render_count::Inside(), SDL_FlushRenderer(__VA_ARGS__))
#define SDL_RenderPresent(...) (::rg::render_count::Inside(), SDL_RenderPresent(__VA_ARGS__))

#endif  // __cplusplus
