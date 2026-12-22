#pragma once
// The Preset Manager (docs/launcher/PRESETS.md): the player's presets on the left, the selected one
// on the right, with what using it would change here, group by group. Opened from Settings > Tools >
// Preset Manager and Settings > Interface > Race, on the start menu or in game. In game a race can
// be neither started nor ended, so its settings can't change during a run.
//
// Names and values in a preset come from other people: they only go into text nodes, or through
// ui::escape when they are part of RML.

#include "presets.hpp"

#include "ui/window.hpp"

#include <cstdint>
#include <memory>
#include <set>
#include <string>

namespace mppm::ui {

class Pane;

class PresetsWindow final : public Window {
public:
    explicit PresetsWindow(std::string selected = {});
    void update() override;

private:
    void build_content(Rml::Element* content);
    void build_current(Pane& pane);
    void build_preset(Pane& pane, const presets::Entry& entry);

    std::string mSelected;       // a preset's file, or "" for Your Settings
    std::string mName;           // the name typed for a new preset
    std::set<std::string> mSkip; // sections of the selected preset the player left out
    presets::Library mLibrary;
    uint64_t mGeneration = 0;
};

// Pushes the Preset Manager over the top document, with one preset selected ("" = Your Settings).
void open_presets_window(std::string selected = {});

// A file dropped on the window: whether it is named like a preset, and adding it to the presets
// (with a notice). `open` shows it in the Preset Manager.
bool is_preset_file(const std::string& path);
void import_preset_file(const std::string& path, bool open);

// Every frame: acts on the answer of an import or export file dialog, also when the window that
// asked is gone.
void update_preset_dialogs();

// Test hook (raw environment), every frame: MPPM_TEST_PRESET="<sec>|<command>[|<text>];..." runs
// save|<name>, import|<path>, use|<name>, race|<name>, end-race, open|<name>, close and code that
// many seconds after the first launcher frame, and logs `mppm: test: preset ...`.
void test_presets();

} // namespace mppm::ui
