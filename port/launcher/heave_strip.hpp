#pragma once
// The strip at the top centre during a Heave match (port/include/p2_vs_heave.h): the rounds each team
// has won, the clock, and a bar that shows how far the marble is from each Onion, with the carry power
// each team has on it. Red's Onion is the left end, Blue's the right one. Only drawn, never focused; it
// lives in the wait overlay's document, so the wait pill sits below it.

#include <RmlUi/Core/ElementDocument.h>

#include <string>

namespace mppm::ui {

class HeaveStrip {
public:
    explicit HeaveStrip(Rml::ElementDocument* document);
    void update();

private:
    void set_text(Rml::Element* element, std::string& shown, std::string text);

    Rml::Element* mRoot = nullptr;
    Rml::Element* mClock = nullptr;
    Rml::Element* mMarble = nullptr;
    Rml::Element* mRounds[2] = {};
    Rml::Element* mPower[2] = {};
    std::string mShownClock;
    std::string mShownRounds[2];
    std::string mShownPower[2];
    int mShownPercent = -1;
    int mShownLead = 0;
    bool mOpen = false;
    bool mUrgent = false;
    bool mWaiting = false;
};

} // namespace mppm::ui
