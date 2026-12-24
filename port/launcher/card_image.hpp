#pragma once
// Where the Memory Card Image save format (backend.cardFileType = card-image) keeps its .raw files:
// <user data>/USA, beside the "Card A" folder of the GCI format. One folder then holds every normal
// save, which is what RecompLauncher backs up and carries between a phone and a PC
// (recomplauncher.json "saves", docs/ANDROID.md "RecompLauncher").
//
// Until 0.1.0-rc.12 the images were in <user data> itself, Aurora's own place for them.
#include <filesystem>

namespace mppm::card_image {

// Moves MemoryCardA/B.USA.raw from `data` into `data`/USA. An image still in the old place was
// written by an older version, or put back from one of its backups, after any earlier move, so it
// wins: the one it replaces is kept in `data`/backups. Returns the folder to use: `data`/USA, or
// `data` when slot A's image could not be moved (the save then stays in use where it is).
std::filesystem::path settle(const std::filesystem::path& data);

// settle() on the user data folder, once per process.
const std::filesystem::path& folder();

} // namespace mppm::card_image
