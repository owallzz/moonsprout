#pragma once
// Download and install of an HD texture pack from inside Moonsprout (Settings > Video > Quality).
//
// The packs on offer are listed in kPackManifest (texture_pack_install.cpp): one place to edit
// when the author releases a new version. The flow, all on background tasks polled from the UI:
//
//   1. HEAD each choice for its size (shown in the chooser).
//   2. GET over HTTPS to <user data>/textures/.download/<file>.zip (borealis::http: resumes a
//      partial file left by a cancel or a dropped connection on the next try).
//   3. Extract only the texture files (Dolphin tex1_* names, .png/.dds) into
//      <user data>/textures/.staging/, after checking free disk space.
//   4. On the main thread: unload the current pack, move an existing textures/<GameID>/ aside to
//      textures/<GameID>.backup-<date>/, move the new one in, delete the zip, turn
//      video.texturePacks on and load it.

#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace mppm::texture_packs {

struct PackChoice {
    const char* id;    // "1080p", "4k"
    const char* label; // button text
    const char* url;
};

struct PackManifest {
    const char* title;
    const char* author;
    const char* version;
    const char* gameId;
    const char* pageUrl;
    const char* supportUrl;
    std::span<const PackChoice> choices;
};

const PackManifest& manifest();

// Size of a choice in bytes, once its HEAD request answered (starts it on first call).
std::optional<uint64_t> choice_size(const PackChoice& choice);

enum class Phase { Idle, Downloading, Extracting, Installing, Done, Failed, Canceled };

struct Status {
    Phase phase       = Phase::Idle;
    uint64_t done     = 0;
    uint64_t total    = 0; // 0 when unknown
    std::string message; // Failed: what went wrong, for the player
};

// Starts installing `choice` (no-op while one is running).
void start_install(const PackChoice& choice);
// Installs a pack .zip the player already has (downloaded by hand); the file is left in place.
void start_install_from_file(const std::string& zipPathUtf8);
void cancel_install();
// Advances the install; call every frame from the UI (main thread). Returns the current state.
Status poll_install();
// Forget a finished/failed/canceled install so a new one can start.
void reset_install();

// "1.2 GB" style text.
std::string format_bytes(uint64_t bytes);

} // namespace mppm::texture_packs
