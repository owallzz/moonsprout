#pragma once

// The menus' scale rule (docs/launcher/DESIGN.md 9.3). Pure, so tests/ui_scale_test.cpp can check it.

#include <algorithm>

namespace mppm::ui {

struct Size2f {
    float width  = 0.0f;
    float height = 0.0f;

    bool operator==(const Size2f&) const = default;
};

// Nothing goes below 2/3, the scale that gives a 640x480 window (the smallest) 960x720 dp.
inline constexpr float kMinUiScale = 2.0f / 3.0f;

// The part of `window` that a picture of `content`'s aspect ratio fills, bars left out. The menus are
// drawn in it: "Original" aspect on a wide window confines them to the 4:3 picture.
inline Size2f picture_size(Size2f window, Size2f content) noexcept {
    if (window.width <= 0.0f || window.height <= 0.0f || content.width <= 0.0f || content.height <= 0.0f) {
        return window;
    }
    const float scale = std::min(window.width / content.width, window.height / content.height);
    return {content.width * scale, content.height * scale};
}

// The largest scale that still leaves `picture` the 960x540 dp the layout holds at.
inline float max_ui_scale(Size2f picture) noexcept {
    if (picture.width <= 0.0f || picture.height <= 0.0f) {
        return 4.0f;
    }
    return std::max(std::min(picture.width / 960.0f, picture.height / 540.0f), kMinUiScale);
}

// The base scale (Menu Size 100%) for a window, in framebuffer pixels. The menus are laid out for a
// 1280x720 dp frame that is stretched to the window, so they keep the same share of a 1920x1080 or
// 3840x2160 window as of a 720p one. In a smaller window that alone would shrink the text with the
// window, so there it stays at the display's own size (`displayScale`) for as long as the compact
// layout has room for it.
inline float automatic_ui_scale(Size2f window, Size2f picture, float displayScale) noexcept {
    const float display = displayScale > 0.0f ? displayScale : 1.0f;
    if (window.width <= 0.0f || window.height <= 0.0f) {
        return display;
    }
    const float fit = std::min(window.width / 1280.0f, window.height / 720.0f);
    return std::max({fit, std::min(display, max_ui_scale(picture)), kMinUiScale});
}

} // namespace mppm::ui
