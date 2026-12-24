// The menus' scale rule (port/launcher/ui/ui_scale.hpp): `ninja -C build-pc ui_scale_test`, then run it.
#include "launcher/ui/ui_scale.hpp"

#include <cmath>
#include <cstdio>

using namespace mppm::ui;

namespace {

int sFailures = 0;

void near(const char* what, float got, float want) {
    if (std::fabs(got - want) > 0.001f) {
        std::printf("FAIL %s: got %.4f, want %.4f\n", what, got, want);
        ++sFailures;
    }
}

float scale(Size2f window, float display = 1.0f) {
    return automatic_ui_scale(window, window, display);
}

} // namespace

int main() {
    // 720p and up: the 1280x720 dp frame stretched to the window, whatever the display's scale.
    near("1280x720", scale({1280, 720}), 1.0f);
    near("1280x960", scale({1280, 960}), 1.0f);
    near("1920x1080", scale({1920, 1080}), 1.5f);
    near("1920x1080 at 125%", scale({1920, 1080}, 1.25f), 1.5f);
    near("3840x2160 at 200%", scale({3840, 2160}, 2.0f), 3.0f);

    // Smaller windows: the display's own size while 960x540 dp fit, then shrinking.
    near("1024x576", scale({1024, 576}), 1.0f);
    near("960x540", scale({960, 540}), 1.0f);
    near("854x480", scale({854, 480}), 480.0f / 540.0f);
    near("800x600", scale({800, 600}), 800.0f / 960.0f);
    near("640x480", scale({640, 480}), 2.0f / 3.0f);
    near("1280x720 at 150%", scale({1280, 720}, 1.5f), 4.0f / 3.0f);
    near("320x240", scale({320, 240}), 2.0f / 3.0f);

    // No jump on the way from one rule to the other, and the layout always keeps 960x540 dp.
    float last = 0.0f;
    for (int w = 640; w <= 2560; ++w) {
        const Size2f window{static_cast<float>(w), static_cast<float>(w) * 0.75f};
        const float s = scale(window);
        if (s < last - 1e-4f || (last > 0.0f && s - last > 0.01f) || window.width / s < 959.9f || window.height / s < 539.9f) {
            std::printf("FAIL sweep at %dx%.0f: %.4f after %.4f\n", w, window.height, s, last);
            ++sFailures;
            break;
        }
        last = s;
    }

    // A 4:3 picture in a wide window: the menus only have the picture.
    const Size2f picture = picture_size({1024, 576}, {640, 480});
    near("picture width", picture.width, 768.0f);
    near("picture height", picture.height, 576.0f);
    near("1024x576 showing 4:3", automatic_ui_scale({1024, 576}, picture, 1.0f), 0.8f);
    near("largest there", max_ui_scale(picture), 0.8f);
    near("tall window, wide picture", picture_size({640, 900}, {1280, 960}).height, 480.0f);

    // Not known yet.
    near("no window", automatic_ui_scale({}, {}, 1.25f), 1.25f);
    near("no window, no display", automatic_ui_scale({}, {}, 0.0f), 1.0f);

    if (sFailures == 0) {
        std::printf("ui_scale_test: ok\n");
    }
    return sFailures == 0 ? 0 : 1;
}
