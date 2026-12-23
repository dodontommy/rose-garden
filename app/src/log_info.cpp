#include "log_info.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "run_log.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_2.h>
#else
#include <sys/utsname.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/types.h>
#endif

#ifndef ROSEGARDEN_VERSION
#define ROSEGARDEN_VERSION "unknown"
#endif

namespace rg::runlog {
namespace {

std::string grouped(uint64_t n) {
  std::string d = std::to_string(n), out;
  for (size_t i = 0; i < d.size(); ++i) {
    if (i && (d.size() - i) % 3 == 0) out += ',';
    out += d[i];
  }
  return out;
}

std::string trimmed(std::string s) {
  const size_t a = s.find_first_not_of(" \t\r\n\"");
  if (a == std::string::npos) return {};
  const size_t b = s.find_last_not_of(" \t\r\n\"");
  return s.substr(a, b - a + 1);
}

std::string compiler() {
  char b[96];
#if defined(__clang__)
  std::snprintf(b, sizeof b, "Clang %d.%d.%d", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(_MSC_VER)
  std::snprintf(b, sizeof b, "MSVC %d.%02d.%d", _MSC_FULL_VER / 10000000, (_MSC_FULL_VER / 100000) % 100,
                _MSC_FULL_VER % 100000);
#elif defined(__GNUC__)
  std::snprintf(b, sizeof b, "GCC %d.%d.%d", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#else
  std::snprintf(b, sizeof b, "an unknown compiler");
#endif
  return b;
}

const char *arch() {
#if defined(_M_X64) || defined(__x86_64__)
  return "x64";
#elif defined(_M_ARM64) || defined(__aarch64__)
  return "arm64";
#else
  return "an unknown processor";
#endif
}

const char *system_of_build() {
#if defined(_WIN32)
  return "Windows";
#elif defined(__APPLE__)
  return "macOS";
#elif defined(__linux__)
  return "Linux";
#else
  return "an unknown system";
#endif
}

#ifdef _WIN32
std::string utf8(const wchar_t *w, int len = -1) {
  if (!w) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
  if (n <= 0) return {};
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, len, out.data(), n, nullptr, nullptr);
  if (len < 0 && !out.empty()) out.pop_back();
  return out;
}

std::string registry_text(HKEY root, const wchar_t *key, const wchar_t *value) {
  wchar_t buf[512];
  DWORD size = sizeof buf;
  if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
  return trimmed(utf8(buf));
}

std::string windows_system() {
  // RtlGetVersion tells the truth where GetVersionEx answers as the program's manifest asks.
  RTL_OSVERSIONINFOW v{};
  v.dwOSVersionInfoSize = sizeof v;
  using RtlGetVersionFn = LONG(WINAPI *)(RTL_OSVERSIONINFOW *);
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (ntdll)
    if (auto get = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void *>(GetProcAddress(ntdll, "RtlGetVersion"))))
      get(&v);
  const wchar_t *cv = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
  std::string product = registry_text(HKEY_LOCAL_MACHINE, cv, L"ProductName");
  // Windows 11 still calls itself Windows 10 there.
  if (v.dwBuildNumber >= 22000 && product.rfind("Windows 10", 0) == 0) product.replace(0, 10, "Windows 11");
  if (product.empty()) product = "Windows";
  const std::string display = registry_text(HKEY_LOCAL_MACHINE, cv, L"DisplayVersion");
  std::string out = "system: " + product + (display.empty() ? "" : " " + display) + " (" +
                    std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." +
                    std::to_string(v.dwBuildNumber) + ")";
  // Under Wine (and Proton, which is Wine), ntdll says so.
  if (ntdll) {
    using Text = const char *(CDECL *)();
    using Host = void(CDECL *)(const char **, const char **);
    const auto version = reinterpret_cast<Text>(reinterpret_cast<void *>(GetProcAddress(ntdll, "wine_get_version")));
    if (version) {
      const auto build = reinterpret_cast<Text>(reinterpret_cast<void *>(GetProcAddress(ntdll, "wine_get_build_id")));
      const auto host = reinterpret_cast<Host>(reinterpret_cast<void *>(GetProcAddress(ntdll, "wine_get_host_version")));
      const std::string build_id = build && build() ? build() : "";
      const char *wv = version();
      const bool proton = build_id.find("Proton") != std::string::npos || build_id.find("proton") != std::string::npos ||
                          GetEnvironmentVariableW(L"STEAM_COMPAT_DATA_PATH", nullptr, 0) > 0;
      out += ", under " + std::string(proton ? "Proton (Wine " : "Wine ") + (wv ? wv : "?") + (proton ? ")" : "");
      if (!build_id.empty()) out += ", build " + build_id;
      if (host) {
        const char *sys = nullptr, *rel = nullptr;
        host(&sys, &rel);
        if (sys) out += ", on " + std::string(sys) + (rel ? " " + std::string(rel) : "");
      }
    }
  }
  return out;
}

std::string processor_name() {
  return registry_text(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                       L"ProcessorNameString");
}
#else
// The value of `key` in a file of "key: value" or key=value lines.
std::string file_value(const char *path, const std::string &key, char sep) {
  std::ifstream in(path);
  std::string l;
  while (std::getline(in, l)) {
    const size_t at = l.find(sep);
    if (at == std::string::npos) continue;
    if (trimmed(l.substr(0, at)) == key) return trimmed(l.substr(at + 1));
  }
  return {};
}

#ifdef __APPLE__
// A string the kernel keeps under `name` (sysctl), or "".
std::string sysctl_text(const char *name) {
  char buf[256] = "";
  size_t size = sizeof buf;
  if (sysctlbyname(name, buf, &size, nullptr, 0) != 0 || size == 0) return {};
  return trimmed(std::string(buf, strnlen(buf, sizeof buf)));
}
#endif

std::string unix_system() {
  utsname u{};
  std::string out = "system: ";
#ifdef __APPLE__
  // macOS's own version ("15.2"), and whether this Intel program runs on Apple Silicon through Rosetta 2.
  const std::string mac = sysctl_text("kern.osproductversion");
  const std::string pretty = mac.empty() ? std::string() : "macOS " + mac;
  int translated = 0;
  size_t tsize = sizeof translated;
  if (sysctlbyname("sysctl.proc_translated", &translated, &tsize, nullptr, 0) != 0) translated = 0;
#else
  const std::string pretty = file_value("/etc/os-release", "PRETTY_NAME", '=');
#endif
  if (!pretty.empty()) out += pretty + ", ";
  // Never the node name: it is the computer's.
  if (uname(&u) == 0) out += std::string(u.sysname) + " " + u.release + " (" + u.machine + ")";
  const char *session = SDL_getenv("XDG_SESSION_TYPE");
  const char *desktop = SDL_getenv("XDG_CURRENT_DESKTOP");
  if (session && *session) out += ", a " + std::string(session) + " session";
  if (desktop && *desktop) out += ", desktop " + std::string(desktop);
  if (SDL_getenv("SteamDeck") || SDL_getenv("STEAM_RUNTIME")) out += ", in Steam's runtime";
#ifdef __APPLE__
  if (translated == 1) out += ", the Intel program run by Rosetta 2 on Apple Silicon";
#endif
  return out;
}

std::string processor_name() {
#ifdef __APPLE__
  return sysctl_text("machdep.cpu.brand_string");  // "Apple M2", "Intel(R) Core(TM) i7-..."
#endif
  std::string n = file_value("/proc/cpuinfo", "model name", ':');
  if (n.empty()) n = file_value("/proc/cpuinfo", "Hardware", ':');
  if (n.empty()) n = file_value("/proc/cpuinfo", "Model", ':');
  return n;
}
#endif

#ifdef _WIN32
// The graphics cards DXGI knows, the one with `luid` (the renderer's) marked.
void log_dxgi_cards(const LUID *luid) {
  const HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
  if (!dxgi) return;
  using Create = HRESULT(WINAPI *)(REFIID, void **);
  const auto create = reinterpret_cast<Create>(reinterpret_cast<void *>(GetProcAddress(dxgi, "CreateDXGIFactory1")));
  IDXGIFactory1 *factory = nullptr;
  if (create && SUCCEEDED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))) && factory) {
    IDXGIAdapter1 *a = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
      DXGI_ADAPTER_DESC1 d{};
      if (a && SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
        const bool drawing = luid && d.AdapterLuid.LowPart == luid->LowPart && d.AdapterLuid.HighPart == luid->HighPart;
        char ids[48];
        std::snprintf(ids, sizeof ids, "PCI %04x:%04x", d.VendorId, d.DeviceId);
        line("graphics card: " + trimmed(utf8(d.Description)) + ", " +
             grouped(static_cast<uint64_t>(d.DedicatedVideoMemory) / (1024 * 1024)) + " MB of its own memory (" + ids +
             ")" + (drawing ? ", the one drawing" : ""));
      }
      if (a) a->Release();
      a = nullptr;
    }
    factory->Release();
  }
  FreeLibrary(dxgi);
}
#endif

}  // namespace

std::vector<std::string> system_lines() {
  std::vector<std::string> out;
#ifdef NDEBUG
  const char *kind = "release";
#else
  const char *kind = "debug";
#endif
  out.push_back(std::string("Rose Garden ") + ROSEGARDEN_VERSION + ", the " + system_of_build() + " build (" + arch() +
                "), made with " + compiler() + " (" + kind + ")");
#ifdef _WIN32
  out.push_back(windows_system());
#else
  out.push_back(unix_system());
#endif
  std::string cpu = processor_name();
  if (cpu.empty()) cpu = "not said by the system";
  std::string simd;
  if (SDL_HasAVX2()) simd = ", with AVX2";
  else if (SDL_HasSSE42()) simd = ", with SSE4.2";
  else if (SDL_HasNEON()) simd = ", with NEON";
  out.push_back("processor: " + cpu + ", " + std::to_string(SDL_GetNumLogicalCPUCores()) + " threads" + simd);
  out.push_back("memory: " + grouped(static_cast<uint64_t>(SDL_GetSystemRAM())) + " MB");
  return out;
}

void log_sdl() {
  const int v = SDL_GetVersion();
  const char *video = SDL_GetCurrentVideoDriver();
  line("SDL " + std::to_string(SDL_VERSIONNUM_MAJOR(v)) + "." + std::to_string(SDL_VERSIONNUM_MINOR(v)) + "." +
       std::to_string(SDL_VERSIONNUM_MICRO(v)) + " (" + SDL_GetRevision() + "), video driver " +
       (video ? video : "none"));
}

void log_displays() {
  int n = 0;
  SDL_DisplayID *ids = SDL_GetDisplays(&n);
  if (!ids || n == 0) {
    line("displays: none found (" + std::string(SDL_GetError()) + ")");
    SDL_free(ids);
    return;
  }
  const SDL_DisplayID primary = SDL_GetPrimaryDisplay();
  for (int i = 0; i < n; ++i) {
    const char *name = SDL_GetDisplayName(ids[i]);
    const SDL_DisplayMode *m = SDL_GetDesktopDisplayMode(ids[i]);
    std::string t = "display " + std::to_string(i + 1) + ": " + (name && *name ? name : "unnamed");
    if (m) {
      char hz[32];
      std::snprintf(hz, sizeof hz, "%.2f", static_cast<double>(m->refresh_rate));
      t += ", " + std::to_string(m->w) + " x " + std::to_string(m->h) + " at " + hz + " Hz";
      if (m->pixel_density != 1.0f) t += " (" + std::to_string(static_cast<int>(m->pixel_density * 100 + 0.5f)) + "% pixel density)";
    }
    const float scale = SDL_GetDisplayContentScale(ids[i]);
    if (scale > 0 && scale != 1.0f) t += ", scaled " + std::to_string(static_cast<int>(scale * 100 + 0.5f)) + "%";
    if (ids[i] == primary) t += ", the main one";
    line(t);
  }
  SDL_free(ids);
}

void log_renderer(SDL_Renderer *r) {
  if (!r) return;
  const char *name = SDL_GetRendererName(r);
  const SDL_PropertiesID p = SDL_GetRendererProperties(r);
  const int max_tex = static_cast<int>(SDL_GetNumberProperty(p, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0));
  line("renderer: " + std::string(name ? name : "unknown") + ", largest texture " + std::to_string(max_tex));
  bool said = false;
#ifdef _WIN32
  LUID luid{};
  bool have_luid = false;
  if (auto *d11 = static_cast<ID3D11Device *>(SDL_GetPointerProperty(p, SDL_PROP_RENDERER_D3D11_DEVICE_POINTER, nullptr))) {
    IDXGIDevice *dx = nullptr;
    if (SUCCEEDED(d11->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void **>(&dx))) && dx) {
      IDXGIAdapter *a = nullptr;
      DXGI_ADAPTER_DESC d{};
      if (SUCCEEDED(dx->GetAdapter(&a)) && a && SUCCEEDED(a->GetDesc(&d))) {
        luid = d.AdapterLuid;
        have_luid = true;
      }
      if (a) a->Release();
      dx->Release();
    }
  } else if (auto *d12 = static_cast<ID3D12Device *>(
                 SDL_GetPointerProperty(p, SDL_PROP_RENDERER_D3D12_DEVICE_POINTER, nullptr))) {
    luid = d12->GetAdapterLuid();
    have_luid = true;
  }
  log_dxgi_cards(have_luid ? &luid : nullptr);
  said = true;
#endif
  if (auto *gpu = static_cast<SDL_GPUDevice *>(SDL_GetPointerProperty(p, SDL_PROP_RENDERER_GPU_DEVICE_POINTER, nullptr))) {
    const SDL_PropertiesID g = SDL_GetGPUDeviceProperties(gpu);
    const char *dev = SDL_GetStringProperty(g, SDL_PROP_GPU_DEVICE_NAME_STRING, nullptr);
    const char *drv = SDL_GetStringProperty(g, SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING, nullptr);
    const char *ver = SDL_GetStringProperty(g, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, nullptr);
    if (dev) {
      line("graphics card (SDL's GPU device): " + std::string(dev) + (drv ? ", driver " + std::string(drv) : "") +
           (ver ? " " + std::string(ver) : ""));
      said = true;
    }
  }
  if (name && std::strncmp(name, "opengl", 6) == 0 && SDL_GL_GetCurrentContext()) {
#ifdef _WIN32
    using GetString = const unsigned char *(__stdcall *)(unsigned int);
#else
    using GetString = const unsigned char *(*)(unsigned int);
#endif
    if (const auto get = reinterpret_cast<GetString>(SDL_GL_GetProcAddress("glGetString"))) {
      const unsigned char *vendor = get(0x1F00), *renderer = get(0x1F01), *version = get(0x1F02);
      if (renderer) {
        line("graphics card (OpenGL): " + std::string(reinterpret_cast<const char *>(renderer)) +
             (vendor ? ", from " + std::string(reinterpret_cast<const char *>(vendor)) : "") +
             (version ? ", OpenGL " + std::string(reinterpret_cast<const char *>(version)) : ""));
        said = true;
      }
    }
  }
#if defined(__linux__)
  if (!said) {
    // The system's own word, by PCI ids, where the renderer does not say.
    for (int i = 0; i < 4; ++i) {
      const std::string dir = "/sys/class/drm/card" + std::to_string(i) + "/device/";
      std::ifstream v(dir + "vendor"), d(dir + "device");
      std::string vendor, device;
      if (v >> vendor && d >> device) {
        line("graphics card: PCI " + vendor + ":" + device + " (card" + std::to_string(i) + ")");
        said = true;
      }
    }
  }
#endif
  if (!said) line("graphics card: not said by the renderer or the system");
}

void log_audio(SDL_AudioDeviceID device) {
  const char *driver = SDL_GetCurrentAudioDriver();
  std::string t = "sound: audio driver " + std::string(driver ? driver : "none");
  if (device) {
    SDL_AudioSpec spec{};
    int frames = 0;
    if (SDL_GetAudioDeviceFormat(device, &spec, &frames)) {
      const char *fmt = SDL_GetAudioFormatName(spec.format);
      t += ", " + grouped(static_cast<uint64_t>(spec.freq)) + " Hz, " + std::to_string(spec.channels) + " channel" +
           (spec.channels == 1 ? "" : "s") + ", " + (fmt ? fmt : "an unknown format") + ", " + std::to_string(frames) +
           " sample frames a buffer";
    }
  } else {
    t += ", no device open";
  }
  line(t);
}

}  // namespace rg::runlog
