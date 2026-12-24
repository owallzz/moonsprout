#pragma once
// The strip at the top centre during a match with its own rules.
//
// Heave (port/include/p2_vs_heave.h): the rounds each team
// has won, the clock, and a bar that shows how far the marble is from each Onion, with the carry power
// each team has on it. Bounty Swap (port/include/p2_vs_bounty.h): the Pikmin of each team, their share of
// all on the bar, and a line about the enemies sent. Red's Onion is the left end, Blue's the right one. Only drawn, never focused; it
// lives in the wait overlay's document, so the wait pill sits below it.

#include <RmlUi/Core/ElementDocument.h>

#include <string>

namespace mppm::ui {

class HeaveStrip {
public:
    explicit HeaveStrip(Rml::ElementDocument* document);
    void update();

private:
    bool update_heave();
    bool update_bounty();
    void show(int seconds, bool suddenDeath, const int (&big)[2], float left, bool waiting);
    void set_text(Rml::Element* element, std::string& shown, std::string text);

    Rml::Element* mRoot = nullptr;
    Rml::Element* mClock = nullptr;
    Rml::Element* mMarble = nullptr;
    Rml::Element* mNote = nullptr;
    Rml::Element* mRounds[2] = {};
    Rml::Element* mPower[2] = {};
    std::string mShownClock;
    std::string mShownNote;
    std::string mShownRounds[2];
    std::string mShownPower[2];
    int mShownPercent = -1;
    int mShownLead = 0;
    bool mOpen = false;
    bool mUrgent = false;
    bool mWaiting = false;
    bool mIncoming = false;
};

} // namespace mppm::ui
