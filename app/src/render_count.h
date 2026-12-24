// The calls the program makes to SDL's renderer, counted where they are made (the light-frame task; findings.md,
// "The program around the board"). This header is put before every C++ source of the program by the build
// (app/CMakeLists.txt: -include / /FI), after SDL's own header, so each drawing call, texture made, picture uploaded and
// render target set is counted with nothing written at the call: a call added anywhere later is counted too.
// LoopCost (loop_cost.h) reads the counts once a loop; the self-test's light-frame step holds them to a limit.
//
// Each wrapper is the call itself with a relaxed increment before it: the same arguments, the same result, the same
// order. A function-like macro is not expanded again inside its own expansion, so the SDL function is called as is.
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

}  // namespace rg::render_count

#define SDL_RenderClear(...) (::rg::render_count::call(), SDL_RenderClear(__VA_ARGS__))
#define SDL_RenderPoint(...) (::rg::render_count::call(), SDL_RenderPoint(__VA_ARGS__))
#define SDL_RenderPoints(...) (::rg::render_count::call(), SDL_RenderPoints(__VA_ARGS__))
#define SDL_RenderLine(...) (::rg::render_count::call(), SDL_RenderLine(__VA_ARGS__))
#define SDL_RenderLines(...) (::rg::render_count::call(), SDL_RenderLines(__VA_ARGS__))
#define SDL_RenderRect(...) (::rg::render_count::call(), SDL_RenderRect(__VA_ARGS__))
#define SDL_RenderRects(...) (::rg::render_count::call(), SDL_RenderRects(__VA_ARGS__))
#define SDL_RenderFillRect(...) (::rg::render_count::call(), SDL_RenderFillRect(__VA_ARGS__))
#define SDL_RenderFillRects(...) (::rg::render_count::call(), SDL_RenderFillRects(__VA_ARGS__))
#define SDL_RenderTexture(...) (::rg::render_count::call(), SDL_RenderTexture(__VA_ARGS__))
#define SDL_RenderTextureRotated(...) (::rg::render_count::call(), SDL_RenderTextureRotated(__VA_ARGS__))
#define SDL_RenderTextureAffine(...) (::rg::render_count::call(), SDL_RenderTextureAffine(__VA_ARGS__))
#define SDL_RenderTextureTiled(...) (::rg::render_count::call(), SDL_RenderTextureTiled(__VA_ARGS__))
#define SDL_RenderTexture9Grid(...) (::rg::render_count::call(), SDL_RenderTexture9Grid(__VA_ARGS__))
#define SDL_RenderTexture9GridTiled(...) (::rg::render_count::call(), SDL_RenderTexture9GridTiled(__VA_ARGS__))
#define SDL_RenderGeometry(...) (::rg::render_count::call(), SDL_RenderGeometry(__VA_ARGS__))
#define SDL_RenderGeometryRaw(...) (::rg::render_count::call(), SDL_RenderGeometryRaw(__VA_ARGS__))
#define SDL_RenderDebugText(...) (::rg::render_count::call(), SDL_RenderDebugText(__VA_ARGS__))
#define SDL_CreateTexture(...) (::rg::render_count::make(), SDL_CreateTexture(__VA_ARGS__))
#define SDL_CreateTextureFromSurface(...) (::rg::render_count::make(), SDL_CreateTextureFromSurface(__VA_ARGS__))
#define SDL_CreateTextureWithProperties(...) (::rg::render_count::make(), SDL_CreateTextureWithProperties(__VA_ARGS__))
#define SDL_UpdateTexture(...) (::rg::render_count::upload(), SDL_UpdateTexture(__VA_ARGS__))
#define SDL_UpdateYUVTexture(...) (::rg::render_count::upload(), SDL_UpdateYUVTexture(__VA_ARGS__))
#define SDL_UpdateNVTexture(...) (::rg::render_count::upload(), SDL_UpdateNVTexture(__VA_ARGS__))
#define SDL_LockTexture(...) (::rg::render_count::upload(), SDL_LockTexture(__VA_ARGS__))
#define SDL_LockTextureToSurface(...) (::rg::render_count::upload(), SDL_LockTextureToSurface(__VA_ARGS__))
#define SDL_SetRenderTarget(...) (::rg::render_count::target(), SDL_SetRenderTarget(__VA_ARGS__))

#endif  // __cplusplus
