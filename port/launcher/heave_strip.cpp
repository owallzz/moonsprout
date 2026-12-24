#include "heave_strip.hpp"

#include "ui/ui.hpp"

#include <fmt/format.h>
#include <p2_vs_heave.h>

#include <algorithm>
#include <cmath>

namespace mppm::ui {

HeaveStrip::HeaveStrip(Rml::ElementDocument* document) {
    mRoot = document->GetElementById("heave");
    mClock = document->GetElementById("heave-clock");
    mMarble = document->GetElementById("heave-marble");
    for (int team = 0; team < 2; ++team) {
        mRounds[team] = document->GetElementById(fmt::format("heave-rounds-{}", team));
        mPower[team] = document->GetElementById(fmt::format("heave-power-{}", team));
    }
}

void HeaveStrip::set_text(Rml::Element* element, std::string& shown, std::string text) {
    if (text != shown) {
        shown = std::move(text);
        set_text_content(element, shown);
    }
}

void HeaveStrip::update() {
    P2HeaveHud hud{};
    const bool open = p2_vs_heave_hud(&hud) != 0;
    if (open != mOpen) {
        mOpen = open;
        mRoot->SetClass("open", open);
    }
    if (!open) {
        return;
    }
    set_text(mClock, mShownClock,
        hud.suddenDeath ? std::string("Sudden death") : fmt::format("{}:{:02}", hud.seconds / 60, hud.seconds % 60));
    const bool urgent = hud.suddenDeath || hud.seconds <= 30;
    if (urgent != mUrgent) {
        mUrgent = urgent;
        mRoot->SetClass("urgent", urgent);
    }
    for (int team = 0; team < 2; ++team) {
        set_text(mRounds[team], mShownRounds[team], fmt::to_string(hud.rounds[team]));
        set_text(mPower[team], mShownPower[team], fmt::to_string(hud.power[team]));
    }
    const int percent = static_cast<int>(std::lround((1.0f - std::clamp(hud.tug, -1.0f, 1.0f)) * 50.0f));
    if (percent != mShownPercent) {
        mShownPercent = percent;
        mMarble->SetProperty("left", fmt::format("{}%", percent));
    }
    const int lead = hud.power[0] == hud.power[1] ? 0 : hud.power[0] > hud.power[1] ? 1 : 2;
    if (lead != mShownLead) {
        mShownLead = lead;
        mRoot->SetClass("lead-red", lead == 1);
        mRoot->SetClass("lead-blue", lead == 2);
    }
    if ((hud.waiting != 0) != mWaiting) {
        mWaiting = hud.waiting != 0;
        mRoot->SetClass("waiting", mWaiting);
    }
}

} // namespace mppm::ui
