#pragma once
// The mod browser (docs/launcher/SETTINGS.md 17, docs/mods/INDEX.md): the mods in the mod list on the
// left, the selected one on the right with Install or Update. Opened from the Mods window at the start
// menu; it looks like that window (mods_ui.hpp, mods.rcss). A new mod is installed turned off.
//
// Every string from the list is untrusted: it goes into text nodes, or through ui::escape.

#include "ui/window.hpp"

#include <memory>
#include <string>

namespace mppm::ui {

class Pane;

class ModBrowserWindow final : public Window {
public:
    explicit ModBrowserWindow(const std::string& id);
    ~ModBrowserWindow() override;
    void update() override;

private:
    void build_content(Rml::Element* content);
    void build_overview(Pane& pane);
    void build_mod(Pane& pane, const std::string& id);

    std::string mSelected; // "" (the overview) or a mod's id
    unsigned mGeneration = 0;
    std::unique_ptr<Component> mPrompts;
};

// Pushes the browser over the top document and fetches the list. `id` selects that mod.
void open_mod_browser_window(const std::string& id = {});

} // namespace mppm::ui
