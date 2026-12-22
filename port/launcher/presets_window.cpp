#include "presets_window.hpp"

#include "branding.hpp"
#include "restart.hpp"

#include "ui/bool_button.hpp"
#include "ui/button.hpp"
#include "ui/icon_button.hpp"
#include "ui/modal.hpp"
#include "ui/pane.hpp"
#include "ui/text_field.hpp"
#include "ui/ui.hpp"

#include <aurora/lib/window.hpp>
#include <borealis/file_select.hpp>
#include <borealis/io.hpp>
#include <fmt/format.h>
#include <mppm/launcher.hpp>
#include <p2_mods.hpp>
#include <p2_net.h>
#include <p2_rando.h>

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace mppm::ui {
namespace {

// Material Symbols glyphs, as in the settings window's help notes.
constexpr const char* kGlyphLock    = "\xEE\xA2\x97"; // lock
constexpr const char* kGlyphInfo    = "\xEE\xA2\x8E"; // info
constexpr const char* kGlyphWarning = "\xEE\x80\x82"; // warning

constexpr const char* kTitle = "Preset Manager";

uint64_t sGeneration = 1; // bumped after every change; an open window rebuilds
std::string sSelect;      // the preset the rebuild selects, when sHaveSelect
bool sHaveSelect = false;

void changed() {
    ++sGeneration;
}

void changed(std::string select) {
    sSelect     = std::move(select);
    sHaveSelect = true;
    ++sGeneration;
}

bool in_game() {
    return !launcher::prelaunch_open();
}

std::string plural(int n, const char* one) {
    return fmt::format("{} {}{}", n, one, n == 1 ? "" : "s");
}

Rml::String note_rml(const char* glyph, const char* cls, const Rml::String& text) {
    return fmt::format("<help-note class=\"{}\"><note-icon>{}</note-icon><note-text>{}</note-text></help-note>", cls,
                       glyph, text);
}

// ---- Dialogs ----

void dismiss(Modal& modal) {
    play_sound(kSoundWindowClose);
    modal.pop();
}

void push_modal(std::unique_ptr<Modal> modal) {
    if (auto* host = top_document()) {
        host->push(std::move(modal));
    } else {
        push_document(std::move(modal));
    }
}

void show_error(Rml::String body) {
    play_sound(kSoundWarning);
    push_modal(std::make_unique<Modal>(Modal::Props{
        .title     = kTitle,
        .bodyText  = std::move(body),
        .actions   = {{.label = "OK", .onPressed = &dismiss}},
        .onDismiss = &dismiss,
        .icon      = "warning",
    }));
}

// Asks first. `run` happens after the dialog is gone.
void confirm(Rml::String title, Rml::String body, Rml::String verb, std::function<void()> run) {
    push_modal(std::make_unique<Modal>(Modal::Props{
        .title    = std::move(title),
        .bodyText = std::move(body),
        .actions =
            {
                {.label = "Cancel", .onPressed = &dismiss},
                {.label     = std::move(verb),
                 .onPressed = [run = std::move(run)](Modal& modal) {
                     modal.pop();
                     run();
                 }},
            },
        .onDismiss = &dismiss,
        .icon      = "warning",
    }));
}

void toast(const char* type, std::string title, std::string content) {
    // The overlay reads a title or text that starts with "<" as RML, and names come from strangers.
    const auto plain = [](std::string text) { return text.starts_with('<') ? " " + text : text; };
    push_toast({.type = type, .title = plain(std::move(title)), .content = plain(std::move(content))});
}

// ---- Actions ----

bool save_current(const std::string& name) {
    std::string file;
    if (auto result = presets::add(presets::capture(name), &file); !result) {
        show_error(result.error);
        return false;
    }
    play_sound(kSoundItemChange);
    changed(file);
    return true;
}

bool import_location(const std::string& location) {
    std::string file;
    if (auto result = presets::import_from(location, &file); !result) {
        show_error(result.error);
        return false;
    }
    play_sound(kSoundItemChange);
    changed(file);
    return true;
}

// A file dialog answers while SDL pumps events, with the game's threads running, or on a thread of
// its own: the answer waits here for update_preset_dialogs, where the UI may be touched.
struct DialogDone {
    bool exported = false; // an export's answer, else an import's
    borealis::file_select::Result result;
};
std::mutex sDialogMutex;
std::optional<DialogDone> sDialogDone;

void begin_import() {
    if (borealis::file_select::busy()) {
        return;
    }
    borealis::file_select::FileOptions options;
    options.parentWindow = aurora::window::get_sdl_window();
    options.filters      = {{"Presets", "json"}, {"All files", "*"}};
    borealis::file_select::open_file(std::move(options), [](borealis::file_select::Result result) {
        std::lock_guard lk(sDialogMutex);
        sDialogDone = DialogDone{false, std::move(result)};
    });
}

void begin_export(const presets::Entry& entry) {
    if (borealis::file_select::busy()) {
        return;
    }
    borealis::file_select::ExportOptions options;
    options.parentWindow   = aurora::window::get_sdl_window();
    options.sourceLocation = presets::path_utf8(entry.file);
    options.suggestedName  = presets::file_stem(entry.preset.name) + ".json";
    options.filters        = {{"Preset", "json"}};
    borealis::file_select::export_file(std::move(options), [](borealis::file_select::Result result) {
        std::lock_guard lk(sDialogMutex);
        sDialogDone = DialogDone{true, std::move(result)};
    });
}

bool use_preset(const presets::Preset& preset, const std::set<std::string>& skip) {
    if (presets::race() != nullptr) {
        return false;
    }
    // Reviewed again here: a setting may have changed since the window was built.
    const presets::Review review = presets::review(preset);
    if (auto result = presets::keep_previous(); !result) {
        show_error(result.error + " Nothing was changed.");
        return false;
    }
    const int applied = presets::apply(review, skip);
    std::fprintf(stderr, "mppm: preset: used '%s': %d settings changed\n", preset.name.c_str(), applied);
    play_sound(kSoundItemChange);
    const bool restart = in_game() && !settings_restart_pending(true).empty();
    toast("success", "Preset in use",
          fmt::format("{} changed.{}", plural(applied, "setting"), restart ? " Some need a restart." : ""));
    changed();
    return true;
}

bool start_race(const presets::Preset& preset) {
    if (in_game() || p2_net_active()) {
        return false;
    }
    if (auto result = presets::race_start(preset); !result) {
        show_error(result.error);
        return false;
    }
    play_sound(kSoundItemChange);
    changed();
    return true;
}

bool end_race() {
    if (in_game() || p2_net_active()) {
        return false;
    }
    if (auto result = presets::race_end(); !result) {
        show_error(result.error);
        return false;
    }
    play_sound(kSoundItemChange);
    changed();
    return true;
}

// ---- Window parts ----

void append_header(Rml::Element* parent, const Rml::String& title, const Rml::String& subtitle) {
    auto* header = append(parent, "mod-header");
    append_text_element(header, "heading", title)->SetClass("long-word", true); // names are free text: the smaller font
    append_text_element(header, "small", subtitle);
}

class ListHeader final : public Component {
public:
    explicit ListHeader(Rml::Element* parent) : Component(append(parent, "header")) {
        append_text_element(mRoot, "section-heading", "Presets");
        add_child<IconButton>(IconButton::Props{
                                  .icon       = "file_download",
                                  .label      = "Import Preset",
                                  .isDisabled = [] { return borealis::file_select::busy(); },
                              })
            .on_pressed(&begin_import);
    }
};

} // namespace

PresetsWindow::PresetsWindow(std::string selected)
    : Window(Props{.tabBar = false, .styleSheets = {"res/rml/mods.rcss", "res/rml/presets.rcss"}}), mSelected(std::move(selected)) {
    mRoot->SetClass("mods", true); // the Mods window's two panes and notes
    mRoot->SetClass("presets", true);
    sHaveSelect = false; // a choice left for a window that was open before
    set_content([this](Rml::Element* content) { build_content(content); });
}

void PresetsWindow::build_content(Rml::Element* content) {
    mGeneration = sGeneration;
    if (std::exchange(sHaveSelect, false)) {
        mSelected = std::move(sSelect);
        mSkip.clear();
    }
    mLibrary = presets::list();
    if (std::ranges::find(mLibrary.entries, mSelected, &presets::Entry::file) == mLibrary.entries.end()) {
        mSelected.clear();
    }

    auto& list = add_child<Pane>(content, Pane::Type::Controlled);
    list.root()->SetClass("list", true);
    auto& detail = add_child<Pane>(content, Pane::Type::Uncontrolled);
    detail.root()->SetClass("detail", true);

    const auto add_entry = [&](const std::string& key, const Rml::String& label, std::function<void(Pane&)> build) {
        auto& entry = list.add_group_button({
            .text       = label,
            .isSelected = [this, key] { return mSelected == key; },
        });
        list.register_control(entry, detail, [this, key, build](Pane& pane) {
            const bool other = mSelected != key;
            if (other) {
                mSelected = key;
                mSkip.clear();
                play_sound(kSoundItemChange);
            }
            build(pane);
            if (other) {
                pane.root()->SetScrollTop(0);
            }
        });
    };

    add_entry("", "Your Settings", [this](Pane& pane) { build_current(pane); });
    list.add_child<ListHeader>();
    if (mLibrary.entries.empty()) {
        append_text_element(list.root(), "list-empty", "No presets yet.");
    }
    for (const auto& entry : mLibrary.entries) {
        add_entry(entry.file, entry.preset.name, [this, entry](Pane& pane) { build_preset(pane, entry); });
    }
    if (mLibrary.unreadable > 0) {
        append_text_element(list.root(), "list-empty",
                            fmt::format("{} in the presets folder can't be read.", plural(mLibrary.unreadable, "file")));
    }

    const auto selected = std::ranges::find(mLibrary.entries, mSelected, &presets::Entry::file);
    if (selected != mLibrary.entries.end()) {
        build_preset(detail, *selected);
    } else {
        build_current(detail);
    }
}

void PresetsWindow::build_current(Pane& pane) {
    append_header(pane.root(), "Your Settings", "Keep them as a preset, or share them");

    if (const auto* race = presets::race()) {
        pane.add_section("Race");
        auto* overview = append(pane.root(), "mod-overview");
        overview->SetClass("on", true);
        append_text_element(overview, "heading", race->name);
        append_text_element(overview, "small",
                            "A race is on. The settings that change the game are locked until you end it. Every racer "
                            "should see the same race code in the corner once the game starts.");
        pane.add_button(ControlledButton::Props{.text = "End Race", .isDisabled = [] {
            return in_game() || p2_net_active();
        }}).on_pressed([] {
            confirm("End race", "Unlock the settings and go back to your own?", "End Race", [] { end_race(); });
        });
        if (in_game()) {
            pane.add_rml(note_rml(kGlyphLock, "lock", "Return to the start menu to end the race."));
        }
    }

    pane.add_section("New preset");
    pane.add_child<TextField>(TextField::Props{
        .key         = "Name",
        .getValue    = [this] { return Rml::String{mName}; },
        .setValue    = [this](Rml::String value) { mName = std::move(value); },
        .placeholder = "My settings",
        .maxLength   = static_cast<int>(presets::kMaxNameChars),
        .setOnChange = true,
    });
    pane.add_button("Save as Preset").on_pressed([this] {
        if (save_current(mName.empty() ? "My settings" : mName)) {
            mName.clear();
        }
    });
    append_text_element(pane.root(), "small",
                        "A preset holds your video, input, audio, gameplay, cheat, interface, speedrun and randomizer "
                        "settings. It never holds your disc, folders, player name, server, window size or controller "
                        "bindings.");

    pane.add_section("From someone else");
    pane.add_button(ControlledButton::Props{
                        .text       = "Import Preset...",
                        .isDisabled = [] { return borealis::file_select::busy(); },
                    })
        .on_pressed(&begin_import);
    append_text_element(pane.root(), "small",
                        "Or drop the file on the window. Importing only adds it to the list: nothing changes until you "
                        "use it.");
}

void PresetsWindow::build_preset(Pane& pane, const presets::Entry& entry) {
    const presets::Preset& preset = entry.preset;
    const presets::Review review  = presets::review(preset);
    const bool racing             = presets::race() != nullptr;
    append_header(pane.root(), preset.name,
                  preset.app.empty() ? std::string("Preset")
                                     : fmt::format("Made with {} {}", branding::kProductName, preset.app));

    Rml::String notes;
    if (review.unknown > 0) {
        notes += note_rml(kGlyphInfo, "info",
                          fmt::format("{} in it {} not known to this version and will be left out.",
                                      plural(review.unknown, "setting"), review.unknown == 1 ? "is" : "are"));
    }
    if (review.notShared > 0) {
        notes += note_rml(kGlyphWarning, "warning",
                          fmt::format("{} in it {} about someone's own computer or account. Presets can't change those, "
                                      "so {} ignored.",
                                      plural(review.notShared, "setting"), review.notShared == 1 ? "is" : "are",
                                      review.notShared == 1 ? "it is" : "they are"));
    }
    if (review.invalid > 0) {
        notes += note_rml(kGlyphWarning, "warning",
                          fmt::format("{} in it {} a value that can't be used and will be left out.",
                                      plural(review.invalid, "setting"), review.invalid == 1 ? "has" : "have"));
    }
    if (review.missing > 0) {
        notes += note_rml(kGlyphInfo, "info",
                          fmt::format("It says nothing about {} of this version. Using it leaves {} as you have {}.",
                                      plural(review.missing, "setting"), review.missing == 1 ? "it" : "them",
                                      review.missing == 1 ? "it" : "them"));
    }
    if (review.cheats) {
        notes += note_rml(kGlyphWarning, "warning", "This preset has cheats on.");
    }
    if (!notes.empty()) {
        pane.add_rml(notes)->SetClass("mods-notes", true);
    }

    pane.add_section("Use it");
    if (review.changes == 0) {
        append_text_element(pane.root(), "small", "Your settings already match this preset.");
    }
    for (const auto& section : review.sections) {
        if (section.changes.empty()) {
            continue;
        }
        const std::string title = section.title;
        const int count         = static_cast<int>(section.changes.size());
        pane.add_child<BoolButton>(BoolButton::Props{
            .key           = title,
            .getValue      = [this, title] { return !mSkip.contains(title); },
            .setValue =
                [this, title](bool on) {
                    if (on) {
                        mSkip.erase(title);
                    } else {
                        mSkip.insert(title);
                    }
                },
            .isDisabled    = [racing] { return racing; },
            .valueOverride = [this, title, count]() -> Rml::String {
                return mSkip.contains(title) ? "Leave as is" : fmt::format("Change {}", count);
            },
        });
    }
    if (review.changes > 0) {
        // Everything left out: nothing to use.
        std::vector<std::string> titles;
        for (const auto& section : review.sections) {
            if (!section.changes.empty()) {
                titles.push_back(section.title);
            }
        }
        pane.add_button(ControlledButton::Props{
                            .text = "Use This Preset",
                            .isDisabled =
                                [this, racing, titles] {
                                    return racing || std::ranges::all_of(titles, [this](const std::string& t) {
                                               return mSkip.contains(t);
                                           });
                                },
                        })
            .on_pressed([this, preset] { use_preset(preset, mSkip); });
        append_text_element(pane.root(), "small",
                            racing ? "End the race first."
                                   : "Your settings are kept first, as \xE2\x80\x9C" "Before the last preset\xE2\x80\x9D in the list.");
    }

    pane.add_section("Race");
    append_text_element(pane.root(), "small",
                        "Everyone in the race imports the same preset and starts it here. The settings that change the "
                        "game (cheats, gameplay, seeds, randomizer) are locked to it until the race is ended on the "
                        "start menu. Your other settings, such as video and audio, stay your own.");
    pane.add_button(ControlledButton::Props{
                        .text       = racing ? "Race Is On" : "Start Race...",
                        .isDisabled = [racing] { return racing || in_game() || p2_net_active(); },
                    })
        .on_pressed([preset] {
            if (const std::string problem = presets::race_problem(preset); !problem.empty()) {
                show_error(problem);
                return;
            }
            const presets::Review now = presets::review(preset);
            std::string body = "Lock the settings that change the game to this preset? You can end the race on the start "
                               "menu, not while playing.";
            if (now.unknown > 0) {
                body += " This preset has settings this version doesn't know: compare the race code before you start.";
            }
            confirm("Start race", body, "Start Race", [preset] { start_race(preset); });
        });
    if (in_game() && !racing) {
        pane.add_rml(note_rml(kGlyphLock, "lock", "Return to the start menu to start a race."));
    }

    pane.add_section("Share it");
    pane.add_button(ControlledButton::Props{
                        .text       = "Export Preset...",
                        .isDisabled = [] { return borealis::file_select::busy(); },
                    })
        .on_pressed([entry] { begin_export(entry); });
    append_text_element(pane.root(), "file-path", presets::path_utf8(entry.file));

    pane.add_section("Danger Zone");
    auto& remove = pane.add_button(ControlledButton::Props{
        .text       = "Delete Preset...",
        .isDisabled = [] { return borealis::file_select::busy(); }, // it may be the file being exported
    });
    remove.root()->SetClass("danger", true);
    remove.on_pressed([file = entry.file] {
        confirm("Delete preset", "Delete this preset? This can't be undone. Your settings stay as they are.", "Delete",
                [file] {
                    if (auto result = presets::remove(file); !result) {
                        show_error(result.error);
                    }
                    changed();
                });
    });
}

void PresetsWindow::update() {
    if (mGeneration != sGeneration) {
        rebuild_content();
        if (top_document() == this) { // not from under a dialog
            focus();
        }
    }
    Window::update();
}

void update_preset_dialogs() {
    using borealis::file_select::Status;
    std::optional<DialogDone> done;
    {
        std::lock_guard lk(sDialogMutex);
        done.swap(sDialogDone);
    }
    if (!done) {
        return;
    }
    const auto& result = done->result;
    // SDL's zenity backend reports a cancel as one empty location.
    const bool chosen = result.status == Status::Selected &&
                        (result.locations.empty() ? done->exported : !result.locations.front().empty());
    if (chosen && done->exported) {
        toast("success", "Preset exported", "Send the file to anyone who wants these settings.");
    } else if (chosen) {
        import_location(result.locations.front());
    } else if (result.status == Status::Failed || result.status == Status::Unsupported) {
        show_error(done->exported ? "The preset couldn't be exported." : "The file picker couldn't be opened.");
    }
}

void open_presets_window(std::string selected) {
    auto window = std::make_unique<PresetsWindow>(std::move(selected));
    if (auto* host = top_document()) {
        host->push(std::move(window));
    } else {
        push_document(std::move(window));
    }
}

bool is_preset_file(const std::string& path) {
    std::string end = path.size() >= 5 ? path.substr(path.size() - 5) : std::string{};
    std::ranges::transform(end, end.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return end == ".json";
}

void import_preset_file(const std::string& path, bool open) {
    std::string file;
    if (auto result = presets::import_from(path, &file); !result) {
        toast("error", "Preset not imported", result.error);
        std::fprintf(stderr, "mppm: preset: not imported: %s\n", result.error.c_str());
        return;
    }
    std::fprintf(stderr, "mppm: preset: imported as %s\n", file.c_str());
    toast("success", "Preset imported", "Find it in Settings > Tools > Preset Manager.");
    if (open) {
        open_presets_window(file);
    } else {
        changed(file);
    }
}

// ---- Test hook ----

void test_presets() {
    struct Step {
        uint64_t atMs;
        std::string command;
        std::string text;
    };
    static std::vector<Step> steps = [] {
        std::vector<Step> out;
        const char* env = std::getenv("MPPM_TEST_PRESET");
        std::string_view rest = env != nullptr ? env : "";
        while (!rest.empty()) {
            const size_t end = rest.find(';');
            const std::string item(rest.substr(0, end));
            rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
            const size_t a = item.find('|');
            if (a == std::string::npos) {
                continue;
            }
            const size_t b = item.find('|', a + 1);
            out.push_back({static_cast<uint64_t>(std::atof(item.substr(0, a).c_str()) * 1000.0),
                           item.substr(a + 1, b == std::string::npos ? b : b - a - 1),
                           b == std::string::npos ? std::string{} : item.substr(b + 1)});
        }
        return out;
    }();
    static uint64_t startMs = 0;
    if (steps.empty()) {
        return;
    }
    if (startMs == 0) {
        startMs = SDL_GetTicks();
    }
    const uint64_t elapsed = SDL_GetTicks() - startMs;
    for (auto it = steps.begin(); it != steps.end();) {
        if (elapsed < it->atMs) {
            ++it;
            continue;
        }
        const Step step = *it;
        it = steps.erase(it);
        const presets::Library library = presets::list();
        const auto entry = std::ranges::find_if(library.entries,
                                                [&](const presets::Entry& e) { return e.preset.name == step.text; });
        const bool found = entry != library.entries.end();
        bool ok = false;
        if (step.command == "save") {
            ok = save_current(step.text);
        } else if (step.command == "import") {
            import_preset_file(step.text, false);
            ok = true;
        } else if (step.command == "use" && found) {
            ok = use_preset(entry->preset, {});
        } else if (step.command == "race" && found) {
            ok = start_race(entry->preset);
        } else if (step.command == "end-race") {
            ok = end_race();
        } else if (step.command == "open") {
            open_presets_window(found ? entry->file : std::string{});
            ok = true;
        } else if (step.command == "close") {
            if (auto* top = dynamic_cast<PresetsWindow*>(top_document())) {
                top->pop();
                ok = true;
            }
        } else if (step.command == "code") {
            std::fprintf(stderr, "mppm: race: code %s\n", presets::running_race_code().c_str());
            ok = true;
        }
        std::fprintf(stderr, "mppm: test: preset %s '%s': %s\n", step.command.c_str(), step.text.c_str(), ok ? "ok" : "refused");
    }
}

} // namespace mppm::ui

namespace mppm::presets {

std::string running_race_code() {
    // The version, not the build id: racers on Windows and Linux run different binaries of it.
    std::string content = branding::kVersion;
    const auto& mounted = mods::mounted();
    content += "\nmods " + (mounted.ran && !mounted.scan.off && mounted.scan.enabledValid > 0 ? mods::hex(mounted.scan.modsHash)
                                                                                                : std::string("none"));
    content += std::string("\nrando ") + p2_rando_permalink();
    return current_race_code(content);
}

} // namespace mppm::presets
