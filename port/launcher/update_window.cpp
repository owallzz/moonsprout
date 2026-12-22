#include "update_window.hpp"

#include "branding.hpp"
#include "menu_bar.hpp"
#include "mppm/launcher.hpp"
#include "p2_online.hpp"
#include "self_update.hpp"
#include "texture_pack_install.hpp"
#include "ui/modal.hpp"
#include "ui/ui.hpp"
#include "update_check.hpp"

#include <fmt/format.h>

#include <memory>
#include <string>

namespace mppm::ui {
namespace {

namespace upd = launcher::self_update;
namespace check = launcher::update_check;
using upd::Phase;

void focus_top() {
    if (auto* doc = top_document()) {
        doc->focus();
    }
}

void push(std::unique_ptr<Document> doc) {
    push_document(std::move(doc));
    focus_top();
}

void close(Modal& modal) {
    play_sound(kSoundWindowClose);
    modal.pop();
}

void open_ready() {
    const std::string version = upd::poll().version;
    push(std::make_unique<Modal>(Modal::Props{
        .title = "Ready to Install",
        .bodyText = fmt::format("{0} v{1} is downloaded and checked. Restart to install it, or keep playing: it "
                                "installs the next time you start {0}. Your settings, saves and mods stay as they are.",
            branding::kProductName, version),
        .actions =
            {
                {.label = "Restart Now",
                    .onPressed =
                        [](Modal& modal) {
                            modal.pop();
                            if (launcher::prelaunch_open()) {
                                upd::restart_and_install();
                            } else {
                                confirm_progress_loss("Restart to install the update?", "Restart",
                                    [] { upd::restart_and_install(); });
                            }
                        },
                    .isDisabled = [] { return mppm::online::active(); }}, // never drop out of a lobby or match
                {.label = "Later", .onPressed = close},
            },
        .onDismiss = close,
        .icon = "restart",
    }));
}

void open_failed(const std::string& title, const std::string& message) {
    push(std::make_unique<Modal>(Modal::Props{
        .title = title,
        .bodyText = message,
        .actions =
            {
                {.label = "Release Page", .onPressed = [](Modal&) { check::open_release(); }},
                {.label = "Close", .onPressed = close},
            },
        .onDismiss = close,
        .icon = "warning",
    }));
}

class ProgressModal : public Modal {
public:
    ProgressModal()
        : Modal(Props{
              .title = fmt::format("Updating {}", branding::kProductName),
              .bodyText = Rml::String("Starting…"),
              .actions = {{.label = "Cancel", .onPressed = [](Modal&) { upd::cancel(); }}},
              .onDismiss = [](Modal&) { upd::cancel(); },
              .icon = "download",
          }) {}

    void update() override {
        const upd::Status s = upd::poll();
        std::string text;
        switch (s.phase) {
        case Phase::Downloading:
            text = s.total != 0 ? fmt::format("Downloading v{}… {} of {} ({}%)", s.version, texture_packs::format_bytes(s.done),
                                      texture_packs::format_bytes(s.total), s.done * 100 / s.total)
                                : fmt::format("Downloading v{}… {}", s.version, texture_packs::format_bytes(s.done));
            break;
        case Phase::Preparing:
            text = "Checking and unpacking the download…";
            break;
        case Phase::Ready:
            pop();
            open_ready();
            return;
        case Phase::Failed:
            pop();
            open_failed("Update Failed", s.message + " Nothing was changed.");
            upd::reset();
            return;
        case Phase::Idle:
        case Phase::Canceled:
            pop();
            upd::reset();
            return;
        }
        if (text != mShown) {
            mShown = text;
            set_body_text(text);
        }
        Modal::update();
    }

private:
    std::string mShown;
};

void open_offer() {
    const upd::Availability can = upd::availability();
    Modal::Props props{
        .title = fmt::format("{} v{}", branding::kProductName, check::latest_version()),
        .bodyText = can.possible ? fmt::format("A new version is available. You have v{}. {} downloads it from GitHub, "
                                               "checks it, and installs it when it restarts. Your settings, saves and mods "
                                               "stay as they are.",
                                       branding::kVersion, branding::kProductName)
                                 : fmt::format("A new version is available. You have v{}. {}{}", branding::kVersion, can.reason,
                                       check::in_flatpak() ? "" : " Get it from the release page."),
        .onDismiss = close,
        .icon = "download",
    };
    if (can.possible) {
        props.actions.push_back({.label = "Update Now", .onPressed = [](Modal& modal) {
            modal.pop();
            upd::begin();
            push(std::make_unique<ProgressModal>());
        }});
    }
    props.actions.push_back({.label = "Release Page", .onPressed = [](Modal&) { check::open_release(); }});
    props.actions.push_back({.label = "Later", .onPressed = close});
    push(std::make_unique<Modal>(std::move(props)));
}

} // namespace

void open_update_window() {
    switch (upd::poll().phase) {
    case Phase::Downloading:
    case Phase::Preparing:
        push(std::make_unique<ProgressModal>());
        return;
    case Phase::Ready:
        open_ready();
        return;
    case Phase::Idle:
    case Phase::Failed:
    case Phase::Canceled:
        break;
    }
    upd::reset();
    if (check::state() == check::State::Available) {
        open_offer();
    }
}

bool show_update_failure_if_any() {
    const std::string why = upd::take_failure();
    if (why.empty()) {
        return false;
    }
    open_failed("Update Undone", fmt::format("{} You are back on v{}, and your settings, saves and mods are unchanged.", why,
                                     branding::kVersion));
    return true;
}

} // namespace mppm::ui
