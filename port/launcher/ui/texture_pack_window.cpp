#include "texture_pack_window.hpp"

#include "modal.hpp"
#include "ui.hpp"
#include "../texture_pack_install.hpp"

#include <aurora/lib/window.hpp>
#include <borealis/file_select.hpp>
#include <fmt/format.h>

#include <SDL3/SDL_misc.h>

#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

namespace mppm::ui {
namespace {

namespace tp = mppm::texture_packs;

std::mutex sPickMutex;
std::string sPickedZip; // set by the file dialog's callback (any thread), taken by the chooser

void focus_top() {
    if (auto* doc = top_document()) {
        doc->focus();
    }
}

void open_progress();

void open_url(const char* url) {
    if (!SDL_OpenURL(url)) {
        std::fprintf(stderr, "mppm: could not open %s: %s\n", url, SDL_GetError());
    }
}

// Progress of the running install; Cancel stops it, Close appears when it has ended.
class ProgressModal : public Modal {
public:
    ProgressModal()
        : Modal(Props{
              .title = tp::manifest().title,
              .bodyText = Rml::String("Starting…"),
              .actions =
                  {
                      {.label = "Cancel",
                          .onPressed = [](Modal&) { tp::cancel_install(); },
                          .isDisabled = [] { return finished(tp::poll_install().phase); }},
                      {.label = "Close",
                          .onPressed = [](Modal& m) { close(m); },
                          .isDisabled = [] { return !finished(tp::poll_install().phase); }},
                  },
              .onDismiss =
                  [](Modal& m) {
                      tp::cancel_install();
                      close(m);
                  },
              .icon = "download",
          }) {}

    void update() override {
        const tp::Status s = tp::poll_install();
        std::string text;
        const auto pct = [&] {
            return s.total != 0 ? fmt::format(" {}%", static_cast<int>(100.0 * s.done / s.total)) : std::string();
        };
        switch (s.phase) {
        case tp::Phase::Idle:
        case tp::Phase::Downloading:
            text = s.total != 0 ? fmt::format("Downloading… {} of {} ({})", tp::format_bytes(s.done),
                                      tp::format_bytes(s.total), pct().substr(1))
                                : fmt::format("Downloading… {}", tp::format_bytes(s.done));
            break;
        case tp::Phase::Extracting:
            text = "Unpacking…" + pct();
            break;
        case tp::Phase::Installing:
            text = "Installing…";
            break;
        case tp::Phase::Done:
            text = fmt::format("Installed. HD textures are on (Settings > Video > HD Texture Packs). "
                               "Thanks to {} for the pack.",
                tp::manifest().author);
            break;
        case tp::Phase::Failed:
            text = s.message;
            break;
        case tp::Phase::Canceled:
            text = "Canceled. A partly downloaded pack is kept, so trying again continues where it stopped.";
            break;
        }
        if (text != mShown) {
            mShown = text;
            set_body_text(text);
        }
        Modal::update();
    }

private:
    static bool finished(tp::Phase p) {
        return p == tp::Phase::Done || p == tp::Phase::Failed || p == tp::Phase::Canceled;
    }
    static void close(Modal& m) {
        play_sound(kSoundWindowClose);
        if (finished(tp::poll_install().phase)) {
            tp::reset_install();
        }
        m.pop();
    }

    std::string mShown;
};

// The choices, with each download's size once the server told it, and the author's credit.
class ChooserModal : public Modal {
public:
    ChooserModal() : Modal(make_props()) {}

    void update() override {
        const std::string text = body();
        if (text != mShown) {
            mShown = text;
            set_body_text(text);
        }
        std::string picked;
        {
            std::lock_guard lk(sPickMutex);
            picked.swap(sPickedZip);
        }
        if (!picked.empty()) {
            tp::start_install_from_file(picked);
            pop();
            open_progress();
            return;
        }
        Modal::update();
    }

private:
    static std::string body() {
        const auto& m = tp::manifest();
        std::string sizes;
        for (const auto& c : m.choices) {
            const auto size = tp::choice_size(c);
            sizes += fmt::format("{}{} {}", sizes.empty() ? " Download size: " : ", ", c.label, size ? tp::format_bytes(*size) : std::string("checking…"));
        }
        return fmt::format("{} by {} (version {}) replaces the game's textures with sharp, redrawn ones. It "
                           "downloads from the author's site and installs into textures/{} in the data folder. "
                           "1080p suits most screens; 4K needs more disk space and video memory.{}. The pack is "
                           "{}'s work: if you enjoy it, consider supporting the author on Patreon.",
            m.title, m.author, m.version, m.gameId, sizes, m.author);
    }

    static Props make_props() {
        const auto& m = tp::manifest();
        Props props{
            .title = m.title,
            .bodyText = body(),
            .onDismiss =
                [](Modal& modal) {
                    play_sound(kSoundWindowClose);
                    modal.pop();
                },
            .icon = "download",
            .isVertical = true,
        };
        for (const auto& c : m.choices) {
            const tp::PackChoice* choice = &c;
            props.actions.push_back({.label = fmt::format("Download {}", c.label),
                .onPressed =
                    [choice](Modal& modal) {
                        tp::start_install(*choice);
                        modal.pop();
                        open_progress();
                    }});
        }
        props.actions.push_back({.label = "Install from a .zip File…", .onPressed = [](Modal&) {
            borealis::file_select::FileOptions options;
            options.parentWindow = aurora::window::get_sdl_window();
            options.filters      = {{"Texture Pack (.zip)", "zip"}, {"All Files", "*"}};
            borealis::file_select::open_file(std::move(options), [](borealis::file_select::Result result) {
                if (result.status == borealis::file_select::Status::Selected && !result.locations.empty() &&
                    !result.locations.front().empty()) {
                    std::lock_guard lk(sPickMutex);
                    sPickedZip = result.locations.front();
                }
            });
        }});
        props.actions.push_back({.label = "Author's Page", .onPressed = [](Modal&) { open_url(tp::manifest().pageUrl); }});
        props.actions.push_back(
            {.label = "Support on Patreon", .onPressed = [](Modal&) { open_url(tp::manifest().supportUrl); }});
        props.actions.push_back({.label = "Close", .onPressed = [](Modal& modal) {
            play_sound(kSoundWindowClose);
            modal.pop();
        }});
        return props;
    }

    std::string mShown;
};

void open_progress() {
    push_document(std::make_unique<ProgressModal>());
    focus_top();
}

} // namespace

void open_texture_pack_window() {
    const auto phase = tp::poll_install().phase;
    if (phase == tp::Phase::Downloading || phase == tp::Phase::Extracting || phase == tp::Phase::Installing) {
        open_progress();
        return;
    }
    tp::reset_install();
    push_document(std::make_unique<ChooserModal>());
    focus_top();
}

} // namespace mppm::ui
