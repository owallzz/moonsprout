#include "heave_strip.hpp"

#include "ui/ui.hpp"

#include <fmt/format.h>
#include <p2_vs_bounty.h>
#include <p2_vs_heave.h>

#include <algorithm>
#include <cmath>

namespace mppm::ui {

HeaveStrip::HeaveStrip(Rml::ElementDocument* document) {
    mRoot = document->GetElementById("heave");
    mClock = document->GetElementById("heave-clock");
    mMarble = document->GetElementById("heave-marble");
    mNote = document->GetElementById("heave-note");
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
    const bool bounty = update_bounty();
    const bool open = bounty || update_heave();
    if (open != mOpen) {
        mOpen = open;
        mRoot->SetClass("open", open);
        mRoot->SetClass("bounty", bounty);
    }
}

bool HeaveStrip::update_heave() {
    P2HeaveHud hud{};
    if (p2_vs_heave_hud(&hud) == 0) {
        return false;
    }
    show(hud.seconds, hud.suddenDeath != 0, hud.rounds, (1.0f - hud.tug) * 0.5f, hud.waiting != 0);
    for (int team = 0; team < 2; ++team) {
        set_text(mPower[team], mShownPower[team], fmt::to_string(hud.power[team]));
    }
    const int lead = hud.power[0] == hud.power[1] ? 0 : hud.power[0] > hud.power[1] ? 1 : 2;
    if (lead != mShownLead) {
        mShownLead = lead;
        mRoot->SetClass("lead-red", lead == 1);
        mRoot->SetClass("lead-blue", lead == 2);
    }
    return true;
}

bool HeaveStrip::update_bounty() {
    P2BountyHud hud{};
    if (p2_vs_bounty_hud(&hud) == 0) {
        return false;
    }
    const int all = hud.pikmin[0] + hud.pikmin[1];
    show(hud.seconds, hud.suddenDeath != 0, hud.pikmin, all > 0 ? static_cast<float>(hud.pikmin[0]) / static_cast<float>(all) : 0.5f, false);
    constexpr const char* kTeams[2] = {"Red", "Blue"};
    std::string note = "Carry beaten enemies home";
    if (hud.incoming >= 0) {
        note = fmt::format("{} heading for {}", hud.enemy, kTeams[hud.incoming]);
    } else if (hud.attackers[0] > 0 && hud.attackers[1] > 0) {
        note = fmt::format("Attackers: {} at Red, {} at Blue", hud.attackers[0], hud.attackers[1]);
    } else if (hud.attackers[0] > 0 || hud.attackers[1] > 0) {
        const int team = hud.attackers[0] > 0 ? 0 : 1;
        note = fmt::format("Attackers: {} at {}", hud.attackers[team], kTeams[team]);
    }
    set_text(mNote, mShownNote, std::move(note));
    const bool incoming = hud.incoming >= 0;
    if (incoming != mIncoming) {
        mIncoming = incoming;
        mRoot->SetClass("incoming", incoming);
    }
    return true;
}

// `left`: where the marker is, 0 = the bar's Red end, 1 = its Blue end.
void HeaveStrip::show(int seconds, bool suddenDeath, const int (&big)[2], float left, bool waiting) {
    set_text(mClock, mShownClock, suddenDeath ? std::string("Sudden death") : fmt::format("{}:{:02}", seconds / 60, seconds % 60));
    const bool urgent = suddenDeath || seconds <= 30;
    if (urgent != mUrgent) {
        mUrgent = urgent;
        mRoot->SetClass("urgent", urgent);
    }
    for (int team = 0; team < 2; ++team) {
        set_text(mRounds[team], mShownRounds[team], fmt::to_string(big[team]));
    }
    const int percent = static_cast<int>(std::lround(std::clamp(left, 0.0f, 1.0f) * 100.0f));
    if (percent != mShownPercent) {
        mShownPercent = percent;
        mMarble->SetProperty("left", fmt::format("{}%", percent));
    }
    if (waiting != mWaiting) {
        mWaiting = waiting;
        mRoot->SetClass("waiting", waiting);
    }
}

} // namespace mppm::ui
