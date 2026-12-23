// Whether a newer Rose Garden is out (docs/plans: launcher-polish, "Update check"): one request to GitHub for the
// latest release of dodontommy/rose-garden, carrying a generic User-Agent ("RoseGarden/<version>") and nothing else
// of the player's, on a thread of its own, so starting never waits for it; offline it simply has no answer. Nothing
// is downloaded or installed: a newer version is offered with a link to its release page, naming the file there made
// for this system (on Linux the tarball or the AppImage, never the Windows zip).
#pragma once
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rg {

// This program's version (app/CMakeLists.txt).
const char *program_version();

struct Release {
  std::string version;  // "0.2.0" (the tag without its v)
  std::string url;      // its page on GitHub
  std::string file;     // the release's file for this system (release_file_for), or "" when it has none
};

// Which of a release's files this program would be replaced by: the Windows zip; on Linux the tarball, or the
// AppImage when the program was started through an AppImage's AppRun (APPDIR set); on a Mac the zip made for its
// processor (Apple Silicon's, also for the Intel app run there through Rosetta 2; an Intel Mac's).
enum class ReleaseSystem { kWindows, kLinuxTarball, kLinuxAppImage, kMacArm64, kMacX64 };
ReleaseSystem this_release_system();

// The name among a release's file `names` made for `system` (packaging/README.md names them:
// RoseGarden-<version>-windows-x64.zip, -linux-x86_64.tar.gz and -linux-x86_64.AppImage, -macos-arm64.zip and
// -macos-x64.zip). On Linux the other Linux file when the one asked for is not there; on Apple Silicon the Intel zip
// when there is no arm64 one (Rosetta 2 runs it); never another system's. "" when there is none.
std::string release_file_for(const std::vector<std::string> &names, ReleaseSystem system);

// The release in GitHub's answer for /releases/latest (JSON): its tag_name, and among its assets the file for this
// system. Null when the answer holds no tag.
std::optional<Release> parse_release(const std::string &json);

// Below 0, 0 or above 0 as version `a` is older than, the same as, or newer than `b`: dotted numbers compared in
// turn ("0.10" is newer than "0.9"), a missing number counting as 0, anything after the numbers ("-rc1") ignored.
int compare_versions(const std::string &a, const std::string &b);

class UpdateCheck {
 public:
  // Starts the request (a check under way is let finish; its answer is then dropped).
  void start();
  bool running() const;
  // Once the answer is in: true and the answer's body when GitHub answered 200, false when it could not be asked
  // (offline, refused, timed out). Empty while it is under way or when nothing was asked.
  std::optional<std::optional<std::string>> take();

 private:
  struct Shared;
  std::shared_ptr<Shared> s_;
};

}  // namespace rg
