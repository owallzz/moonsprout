#pragma once
// Per-player Menu Buttons (settings input.p1MenuButtons..p4MenuButtons; docs/launcher/SETTINGS.md
// 4). Its own header so settings.hpp needs no PAD headers; settings.hpp has its name table and
// mppm/controller_layout.hpp the remap.
//   Match:         menus use the gameplay A and B (no remap).
//   BottomConfirm: the bottom face button confirms and the right one backs out, in menus only.
//   RightConfirm:  the right face button confirms and the bottom one backs out, in menus only.

#include <cstdint>

namespace mppm {

enum class MenuButtons : std::uint8_t { Match, BottomConfirm, RightConfirm };

} // namespace mppm
