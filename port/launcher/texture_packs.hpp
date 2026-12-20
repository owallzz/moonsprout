#pragma once
// HD texture packs: Dolphin-style custom textures loaded through Aurora's texture replacement
// (extern/aurora/include/aurora/texture.hpp).
//
// A pack is a folder of .png/.dds files named the way Dolphin names them
// (tex1_{w}x{h}[_m]_{texhash}[_{tluthash}]_{fmt}.png), in
//
//     <user data>/textures/<GameID>/        e.g. .../mppm/textures/GPVE01/
//
// the same layout as Dolphin's Load/Textures/<GameID>/, so a pack made for Dolphin is copied in as
// is. Subfolders are searched; zip files are not (unpack them). Aurora only indexes the file names
// here; each image is decoded the first time the game draws its texture.
//
// video.texturePacks turns loading on or off at runtime. With no pack installed nothing is
// registered, and Aurora skips texture hashing entirely (no cost, no log lines).
// tools.dumpTextures (Restart) makes Aurora write every texture it draws that has no replacement to
// <user data>/texture_dumps/ under its Dolphin name, for pack makers.

#include <filesystem>
#include <string>

namespace mppm::texture_packs {

// The folder for one game's pack: <user data>/textures/<gameId>/.
std::filesystem::path pack_dir(const std::string& gameId);

// The disc is open: remember its game ID (from the disc header; GPVE01 when it can't be read),
// load its pack if video.texturePacks is on, and follow the setting from now on.
void on_disc_opened(const std::string& discPath);

// Unloads the pack while its folder is replaced (texture_pack_install.cpp), then loads it again
// as video.texturePacks says.
void suspend();
void resume();

} // namespace mppm::texture_packs
