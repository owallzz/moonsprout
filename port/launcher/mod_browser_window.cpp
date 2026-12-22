#include "mod_browser_window.hpp"

#include "mod_browser.hpp"
#include "mods_ui.hpp"
#include "p2_mods.hpp"
#include "settings.hpp"
#include "ui/format.hpp"
#include "ui/icon_button.hpp"
#include "ui/modal.hpp"
#include "ui/pane.hpp"

#include <SDL3/SDL_misc.h>
#include <fmt/format.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace mppm::ui {
namespace {

namespace browser = launcher::mod_browser;
using browser::ListState;
using browser::Phase;
using mods::pure::IndexMod;
using namespace mods_ui;

constexpr size_t kListNameChars = 34;

const char* kBody = "Mods made by other players, from the Moonsprout mod list. Installing one downloads it from its "
                    "author's site, checks it and puts it in your mods folder. It stays off until you turn it on.";
const char* kEmpty = "The mod list is empty for now. When authors add their mods, they show up here.";

enum class Installed { No, Older, Same, Newer };

const mods::ModInfo* installed_mod(const std::string& id) {
    for (const auto& mod : browser::installed()) {
        if (mod.id == id) {
            return &mod;
        }
    }
    return nullptr;
}

Installed installed_state(const IndexMod& mod) {
    const mods::ModInfo* have = installed_mod(mod.id);
    if (have == nullptr) {
        return Installed::No;
    }
    if (have->version.empty()) { // its mod.json can't be read: installing repairs it
        return Installed::Older;
    }
    const int order = mods::pure::compare_semver(have->version, mod.version);
    return order < 0 ? Installed::Older : order == 0 ? Installed::Same : Installed::Newer;
}

std::string state_word(const IndexMod& mod) {
    switch (installed_state(mod)) {
    case Installed::Older:
        return mod.compatible ? "Update available" : "Installed";
    case Installed::Same:
    case Installed::Newer:
        return "Installed";
    case Installed::No:
        break;
    }
    return mod.compatible ? (mod.author.empty() ? "v" + mod.version : "by " + clip(mod.author, 40)) : "Needs a newer Moonsprout";
}

// How the list's address reads on screen.
std::string source_text() {
    const std::string& url = settings().mods.indexUrl.get();
    return url.empty() ? "None" : url;
}

void close(Modal& modal) {
    play_sound(kSoundWindowClose);
    modal.pop();
}

void push(std::unique_ptr<Document> doc) {
    push_document(std::move(doc));
    if (auto* top = top_document()) {
        top->focus();
    }
}

void open_result(Rml::String title, Rml::String body, Rml::String icon) {
    push(std::make_unique<Modal>(Modal::Props{
        .title     = std::move(title),
        .bodyText  = std::move(body),
        .actions   = {{.label = "OK", .onPressed = close}},
        .onDismiss = close,
        .icon      = std::move(icon),
    }));
}

class InstallModal final : public Modal {
public:
    InstallModal()
        : Modal(Props{
              .title     = browser::status().update ? "Updating Mod" : "Installing Mod",
              .bodyText  = Rml::String("Starting\xE2\x80\xA6"),
              .actions   = {{.label = "Cancel", .onPressed = [](Modal&) { browser::cancel(); }}},
              .onDismiss = [](Modal&) { browser::cancel(); },
              .icon      = "download",
          }) {}

    void update() override {
        const browser::Status s = browser::status();
        const std::string name  = clip(s.name, 40);
        std::string text;
        switch (s.phase) {
        case Phase::Downloading:
            text = fmt::format("Downloading {} v{}\xE2\x80\xA6 {} of {}", name, s.version, format_bytes(std::min(s.done, s.total)),
                               format_bytes(s.total));
            break;
        case Phase::Installing:
            text = fmt::format("Checking and unpacking {}\xE2\x80\xA6", name);
            break;
        case Phase::Done:
            finish("Mod Installed",
                   s.update ? fmt::format("{} is now v{}. The version you had is in the .previous folder in your mods folder.", name, s.version)
                            : fmt::format("{} v{} is in your mods folder. Turn it on in the Mods window to use it.", name, s.version),
                   "success");
            return;
        case Phase::Failed:
            finish("Mod Not Installed", s.message, "warning");
            return;
        case Phase::Idle:
        case Phase::Canceled:
            browser::reset();
            pop();
            return;
        }
        if (text != mShown) {
            mShown = text;
            set_body_text(text);
        }
        Modal::update();
    }

private:
    void finish(const char* title, const std::string& body, const char* icon) {
        browser::reset();
        pop();
        open_result(title, body, icon);
    }
    std::string mShown;
};

void open_page(const std::string& url) {
    // The parser accepted only https addresses; this goes to the system's URL handler.
    if (!mods::pure::is_https_url(url) || !SDL_OpenURL(url.c_str())) {
        open_result("Mod Page", "The page couldn't be opened in your browser.", "warning");
    }
}

// The list pane's header with the Refresh button.
class ListHeader final : public Component {
public:
    explicit ListHeader(Rml::Element* parent) : Component(append(parent, "header")) {
        append_text_element(mRoot, "section-heading", "Mod List");
        auto& refresh = add_child<IconButton>(IconButton::Props{
            .icon       = "refresh",
            .label      = "Refresh",
            .isDisabled = [] { return browser::list_state() == ListState::Loading; },
        });
        refresh.on_pressed([] { browser::refresh(); });
    }
};

} // namespace

ModBrowserWindow::ModBrowserWindow(const std::string& id)
    : Window(Props{.tabBar = false, .styleSheets = {"res/rml/mods.rcss"}}), mSelected(id) {
    mRoot->SetClass("mods", true);
    browser::refresh();
    mGeneration = browser::generation();
    set_content([this](Rml::Element* content) { build_content(content); });
    mPrompts = std::make_unique<Prompts>(mRoot);
}

ModBrowserWindow::~ModBrowserWindow() = default;

void ModBrowserWindow::build_content(Rml::Element* content) {
    auto& list = add_child<Pane>(content, Pane::Type::Controlled);
    list.root()->SetClass("list", true);
    auto& detail = add_child<Pane>(content, Pane::Type::Uncontrolled);
    detail.root()->SetClass("detail", true);
    detail.set_focus_disabled(true);

    const auto& all = browser::list().mods;
    const auto known = [&](const std::string& id) {
        return std::ranges::any_of(all, [&](const IndexMod& mod) { return mod.id == id; });
    };
    // A mod asked for before the list arrived keeps its place until it does.
    const bool waiting = browser::list_state() == ListState::Loading;
    if (!mSelected.empty() && !known(mSelected) && !waiting) {
        mSelected.clear();
    }
    const std::string shown = known(mSelected) ? mSelected : std::string();

    const auto add_entry = [&](const std::string& id, const Rml::String& label, const Rml::String& state) {
        auto& entry = list.add_group_button({
            .text       = id.empty() ? label : Rml::String{},
            .isSelected = [this, id, waiting] { return mSelected == id || (waiting && id.empty() && browser::list().mods.empty()); },
        });
        entry.root()->SetClass("mod-entry", !id.empty());
        if (!id.empty()) {
            if (auto* key = entry.root()->GetFirstChild(); key != nullptr && key->GetTagName() == "key") {
                append_text_element(key, "mod-name", label);
                append_text_element(key, "mod-state", state);
            }
        }
        list.register_control(entry, detail, [this, id](Pane& pane) {
            const bool changed = mSelected != id;
            if (changed) {
                mSelected = id;
                play_sound(kSoundItemChange);
            }
            id.empty() ? build_overview(pane) : build_mod(pane, id);
            if (changed) {
                pane.root()->SetScrollTop(0);
            }
        });
    };
    add_entry({}, "Overview", {});
    list.add_child<ListHeader>();
    if (all.empty()) {
        append_text_element(list.root(), "list-empty",
                            waiting                                          ? "Loading\xE2\x80\xA6"
                            : browser::list_state() == ListState::Failed ? "Not available."
                                                                         : "No mods yet.");
    }
    for (const IndexMod& mod : all) {
        add_entry(mod.id, clip(mod.name, kListNameChars), state_word(mod));
    }
    shown.empty() ? build_overview(detail) : build_mod(detail, shown);
}

void ModBrowserWindow::build_overview(Pane& pane) {
    auto* header = append(pane.root(), "mod-header");
    append_text_element(header, "heading", "Browse Mods");
    const size_t count = browser::list().mods.size();
    const ListState state = browser::list_state();
    append_text_element(header, "small", state == ListState::Loading  ? std::string("Loading the mod list\xE2\x80\xA6")
                                         : state == ListState::Failed ? std::string("The mod list isn't available.")
                                                                      : fmt::format("{} mod{}", count, count == 1 ? "" : "s"));
    if (state == ListState::Failed) {
        pane.add_rml(note_rml(kGlyphError, "error", escape(browser::list_error())))->SetClass("mods-notes", true);
        pane.add_button("Try Again").on_pressed([] { browser::refresh(); });
    }
    append_text_element(pane.root(), "p", state == ListState::Ready && count == 0 ? kEmpty : kBody)->SetClass("mods-body", true);
    if (const auto& updates = browser::updates(); !updates.empty()) {
        pane.add_section("Updates");
        for (const auto& update : updates) {
            append_text_element(pane.root(), "small", fmt::format("{}: v{} to v{}", clip(update.name, 40), update.from, update.to));
        }
    }
    pane.add_section("Where the list comes from");
    append_text_element(pane.root(), "file-path", source_text());
    append_text_element(pane.root(), "small", "Settings, Interface, Mod List changes it.");
    if (const size_t skipped = browser::list().skipped.size(); skipped > 0) {
        append_text_element(pane.root(), "small", fmt::format("{} {} left out because of a mistake in the list.", skipped,
                                                              skipped == 1 ? "entry was" : "entries were"));
    }
}

void ModBrowserWindow::build_mod(Pane& pane, const std::string& id) {
    const auto& all = browser::list().mods;
    const auto it   = std::ranges::find_if(all, [&](const IndexMod& m) { return m.id == id; });
    if (it == all.end()) {
        return;
    }
    const IndexMod& mod        = *it;
    const mods::ModInfo* have  = installed_mod(mod.id);
    const Installed state      = installed_state(mod);
    const std::string locked   = browser::locked_reason();
    if (!locked.empty()) {
        pane.add_rml(note_rml(kGlyphLock, "lock", escape(locked)))->SetClass("mods-notes", true);
    }

    auto* header = append(pane.root(), "mod-header");
    pane.add_child<ClampedHeading>(mod.name, 2);
    if (auto* heading = pane.root()->GetLastChild()) {
        heading->SetClass("long-word", longest_word(mod.name) > 14);
        header->AppendChild(pane.root()->RemoveChild(heading));
    }
    std::string subtitle = fmt::format("v{} {} {}", mod.version, kDot, mod.id);
    if (!mod.author.empty()) {
        subtitle += fmt::format(" {} by {}", kDot, mod.author);
    }
    append_text_element(header, "small", subtitle);

    auto* overview = append(pane.root(), "mod-overview");
    overview->SetClass("on", have != nullptr);
    overview->SetClass("problem", have == nullptr && !mod.compatible);
    append_text_element(overview, "heading",
                        state == Installed::Older && !have->version.empty() ? fmt::format("You have v{}", have->version)
                        : state == Installed::Older                         ? std::string("Installed, but it can't be read")
                        : state == Installed::Same                          ? std::string("Installed")
                        : state == Installed::Newer ? fmt::format("You have a newer version, v{}", have->version)
                        : !mod.compatible           ? fmt::format("Needs Moonsprout {} or newer", mod.minMppm.substr(2))
                                                    : std::string("Not installed"));
    append_text_element(overview, "small", fmt::format("{} download {} {}", format_bytes(mod.size), kDot,
                                                       mod.cosmetic ? "Changes looks only" : "Changes gameplay"));
    if (state == Installed::Older && !mod.compatible) {
        append_text_element(overview, "p", fmt::format("v{} needs Moonsprout {} or newer.", mod.version, mod.minMppm.substr(2)));
    }
    if (!mod.description.empty()) {
        append_text_element(overview, "p", mod.description);
    }

    if (state == Installed::No || state == Installed::Older) {
        const bool can = mod.compatible && locked.empty();
        auto& button   = pane.add_button(ControlledButton::Props{
              .text       = state == Installed::No ? Rml::String("Install") : fmt::format("Update to v{}", mod.version),
              .isDisabled = [can] { return !can; },
        });
        button.on_pressed([this, id] {
            if (browser::install(id)) {
                push(std::make_unique<InstallModal>());
            } else {
                play_sound(kSoundWarning);
            }
        });
    }
    if (!mod.homepage.empty()) {
        pane.add_button("Open Mod Page").on_pressed([url = mod.homepage] { open_page(url); });
        append_text_element(pane.root(), "file-path", mod.homepage);
    }
    append_text_element(pane.root(), "small", "Made by its author, not by Moonsprout. Mods change game data; they can't contain programs.");
}

void ModBrowserWindow::update() {
    if (browser::generation() != mGeneration) {
        mGeneration = browser::generation();
        const bool front = top_document() == this;
        rebuild_content();
        if (front) {
            focus();
        }
    }
    if (mPrompts) {
        mPrompts->update();
    }
    Window::update();
}

void open_mod_browser_window(const std::string& id) {
    auto window = std::make_unique<ModBrowserWindow>(id);
    if (auto* host = top_document()) {
        host->push(std::move(window));
    } else {
        push_document(std::move(window));
    }
}

} // namespace mppm::ui
