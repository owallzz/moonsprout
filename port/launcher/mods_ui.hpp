#pragma once
// Pieces the Mods window and the mod browser share (mods_window.cpp, mod_browser_window.cpp). Both use
// the same layout and stylesheet (res/rml/mods.rcss).

#include "mppm/controller_layout.hpp"
#include "ui/button.hpp"
#include "ui/clamped_text.hpp"
#include "ui/input.hpp"
#include "ui/modal.hpp"
#include "ui/ui.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace mppm::ui::mods_ui {

// Material Symbols glyphs, as in the settings window's help notes (settings_window.cpp).
inline constexpr const char* kGlyphLock    = "\xEE\xA2\x97"; // lock
inline constexpr const char* kGlyphRestart = "\xEF\x81\x93"; // restart_alt
inline constexpr const char* kGlyphInfo    = "\xEE\xA2\x8E"; // info
inline constexpr const char* kGlyphWarning = "\xEE\x80\x82"; // warning
inline constexpr const char* kGlyphError   = "\xEE\x80\x80"; // error

inline constexpr const char* kDot = "\xC2\xB7";      // middle dot
inline constexpr const char* kEllipsis = "\xE2\x80\xA6";

// At most `maxChars` code points, ending in an ellipsis when cut (never inside a UTF-8 sequence).
inline std::string clip(const std::string& text, size_t maxChars) {
    size_t chars = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
            if (chars == maxChars) {
                std::string out = text.substr(0, i);
                while (!out.empty() && out.back() == ' ') {
                    out.pop_back();
                }
                return out + kEllipsis;
            }
            ++chars;
        }
    }
    return text;
}

// Code points in the longest run without a space (a heading in the big font wraps inside a word
// longer than about 14, leaving a letter or two alone on the next line).
inline size_t longest_word(const std::string& text) {
    size_t best = 0;
    size_t run = 0;
    for (unsigned char c : text) {
        if (c == ' ') {
            run = 0;
        } else if ((c & 0xC0) != 0x80) {
            best = std::max(best, ++run);
        }
    }
    return best;
}

inline Rml::String note_rml(const char* glyph, const char* cls, const Rml::String& text) {
    return fmt::format("<help-note class=\"{}\"><note-icon>{}</note-icon><note-text>{}</note-text></help-note>", cls,
                       glyph, text);
}

inline void show_message(Rml::String title, Rml::String body) {
    const auto dismiss = [](Modal& modal) {
        play_sound(kSoundWindowClose);
        modal.pop();
    };
    auto modal = std::make_unique<Modal>(Modal::Props{
        .title     = std::move(title),
        .bodyText  = std::move(body),
        .actions   = {{.label = "OK", .onPressed = dismiss}},
        .onDismiss = dismiss,
        .icon      = "warning",
    });
    if (auto* host = top_document()) {
        host->push(std::move(modal));
    } else {
        push_document(std::move(modal));
    }
}

inline bool is_focused(const Component* component) {
    if (component == nullptr) {
        return false;
    }
    auto* context = component->root()->GetContext();
    return context != nullptr && context->GetFocusElement() == component->root();
}

// Text whose content changes while it is on screen (the content hash, once the worker is done).
// Never a focus target.
class LiveText final : public Component {
public:
    LiveText(Rml::Element* parent, const Rml::String& tag, std::function<std::string()> text)
        : Component(append(parent, tag)), mText(std::move(text)) {
        update();
    }
    void update() override {
        std::string text = mText();
        if (text != mCurrent) {
            set_text_content(mRoot, text);
            mCurrent = std::move(text);
        }
        Component::update();
    }
    bool focus() override { return false; }

private:
    std::function<std::string()> mText;
    std::string mCurrent = "\x01";
};

// Like LiveText, as RML (help notes); hidden while empty.
class LiveRml final : public Component {
public:
    LiveRml(Rml::Element* parent, const Rml::String& tag, std::function<Rml::String()> rml)
        : Component(append(parent, tag)), mRml(std::move(rml)) {
        update();
    }
    void update() override {
        Rml::String rml = mRml();
        if (rml != mCurrent) {
            mRoot->SetInnerRML(rml);
            set_display(mRoot, rml.empty() ? Rml::Style::Display::None : Rml::Style::Display::Block);
            mCurrent = std::move(rml);
        }
        Component::update();
    }
    bool focus() override { return false; }

private:
    std::function<Rml::String()> mRml;
    Rml::String mCurrent = "\x01";
};

// A heading clipped to a number of lines (a mod's name can be up to 64 characters).
class ClampedHeading final : public Component {
public:
    ClampedHeading(Rml::Element* parent, const Rml::String& text, int lines) : Component(append(parent, "heading")) {
        add_child<ClampedText>(text, lines);
    }
    bool focus() override { return false; }
};

// Button prompts at the bottom of the window (DESIGN 5.17), in the shared <button-prompts> markup
// (global.rcss): the face button of the last used pad, else the key; hidden after a mouse click.
class Prompts final : public Component {
public:
    explicit Prompts(Rml::Element* parent) : Component(append(parent, "button-prompts")) {
        mRoot->SetClass("mods-prompts", true);
        mSelect = add("Enter", "Select");
        mBack   = add("Esc", "Back");
        update();
    }
    void update() override {
        const bool hidden = input::last_input_pointer();
        if (hidden != mRoot->IsClassSet("hidden")) {
            mRoot->SetClass("hidden", hidden);
        }
        // The pad's printed names for its confirm and back buttons (controller_layout.hpp).
        const bool pad = input::last_input_gamepad();
        const Rml::String select = pad ? controls::prompt_label_or(controls::PromptAction::Confirm, "A") : "Enter";
        const Rml::String back = pad ? controls::prompt_label_or(controls::PromptAction::Back, "B") : "Esc";
        if (select != mSelectText || back != mBackText) {
            mSelectText = select;
            mBackText = back;
            for (auto [glyph, text] : {std::pair{mSelect, &select}, std::pair{mBack, &back}}) {
                glyph->SetClass("key", !pad);
                set_text_content(glyph, *text);
            }
        }
    }
    bool focus() override { return false; }

private:
    Rml::Element* add(const char* key, const char* label) {
        auto* prompt = append(mRoot, "prompt");
        auto* glyph = append_text_element(prompt, "glyph", key);
        append_text_element(prompt, "label", label);
        return glyph;
    }
    Rml::Element* mSelect = nullptr;
    Rml::Element* mBack = nullptr;
    Rml::String mSelectText;
    Rml::String mBackText;
};

} // namespace mppm::ui::mods_ui
