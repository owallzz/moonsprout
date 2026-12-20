#pragma once
// The folder that holds settings, saves, mods, input bindings and online logs.
//
// Normally that is SDL's per-user folder, SDL_GetPrefPath(nullptr, "mppm") (the name is
// mppm::branding::kDataDirName). A portable install, marked by a file named "portable.txt" next to
// the executable (the Windows portable zip ships one), keeps everything in "<exe folder>/data/"
// instead, so it can live on a USB stick.
//
// Started by RecompLauncher, which sets RECOMPLAUNCHER_DATA to the game's own data folder
// (<install>/recompdata), everything goes there instead, ahead of portable.txt: the launcher moves,
// backs up and uninstalls the game as its folder, and on Linux the folder beside the executable is
// replaced on every update (docs: RecompLauncher DEVELOPERS.md, "Where your game writes").
//
// The result is UTF-8, ends with a path separator, and is empty when no folder could be made.
// Computed once per process.
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include <string>

namespace mppm {

// True when RecompLauncher started this process (RECOMPLAUNCHER=1). The launcher installs and
// updates Moonsprout itself, so the update check stays off.
inline bool started_by_recomplauncher() {
    const char* v = SDL_getenv("RECOMPLAUNCHER");
    return v != nullptr && v[0] == '1' && v[1] == '\0';
}

// RECOMPLAUNCHER_DATA (UTF-8, through SDL's environment), or empty.
inline std::string recomplauncher_data_dir() {
    const char* v = SDL_getenv("RECOMPLAUNCHER_DATA");
    return v != nullptr ? std::string(v) : std::string();
}

inline const std::string& data_dir_utf8() {
    static const std::string sDir = [] {
        std::string dir = recomplauncher_data_dir();
        if (!dir.empty()) {
            // A drive root keeps its separator: "C:" alone is the drive's current folder.
            while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\') && dir[dir.size() - 2] != ':') {
                dir.pop_back();
            }
            // The launcher makes the folder before it starts the game; this is a no-op then.
            if (SDL_CreateDirectory(dir.c_str())) {
                if (dir.back() != '/' && dir.back() != '\\') { // a root (/ or C:\) has one already
#ifdef _WIN32
                    dir += '\\';
#else
                    dir += '/';
#endif
                }
                return dir;
            }
            dir.clear(); // unusable: fall back to the usual places
        }
        if (const char* base = SDL_GetBasePath(); base != nullptr && base[0] != '\0') {
            const std::string baseDir = base; // ends with the platform's separator
            SDL_PathInfo info{};
            if (SDL_GetPathInfo((baseDir + "portable.txt").c_str(), &info) && info.type == SDL_PATHTYPE_FILE) {
                dir = baseDir + "data";
                if (SDL_CreateDirectory(dir.c_str())) {
                    dir += baseDir.back();
                    return dir;
                }
                dir.clear(); // read-only folder: fall back to the per-user folder
            }
        }
        if (char* pref = SDL_GetPrefPath(nullptr, "mppm")) {
            dir = pref;
            SDL_free(pref);
        }
        return dir;
    }();
    return sDir;
}

// True when data_dir_utf8() is the portable "<exe folder>/data/" folder.
inline bool data_dir_is_portable() {
    const char* base = SDL_GetBasePath();
    if (base == nullptr || base[0] == '\0') {
        return false;
    }
    // Compared in full: RecompLauncher's folder also sits inside the exe folder on Windows.
    const std::string baseDir = base;
    return data_dir_utf8() == baseDir + "data" + baseDir.back();
}

} // namespace mppm
