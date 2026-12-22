#include "update_check.hpp"

#include "branding.hpp"
#include "p2_data_dir.hpp"
#include "settings.hpp"
#include "update_core.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>
#include <borealis/update.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

namespace mppm::launcher::update_check {
namespace {

const borealis::AppInfo kAppInfo{
    .orgName     = "",
    .appName     = branding::kProductName,
    .githubOwner = branding::kGitHubOwner,
    .githubRepo  = branding::kGitHubRepo,
};

State sState = State::Idle;
bool sStarted = false; // once per process unless forced
unsigned sGeneration = 0;
std::string sLatestVersion;
std::string sReleaseUrl;
std::vector<borealis::update::Asset> sAssets;
borealis::Task<borealis::update::Result> sTask;

void set_state(State state) {
    if (sState != state) {
        sState = state;
        sGeneration++;
    }
}

std::string strip_v(std::string_view tag) {
    if (!tag.empty() && (tag.front() == 'v' || tag.front() == 'V')) {
        tag.remove_prefix(1);
    }
    return std::string(tag);
}

bool is_https_url(std::string_view url) {
    constexpr std::string_view kPrefix = "https://";
    return url.size() > kPrefix.size() && url.starts_with(kPrefix) &&
           std::ranges::none_of(url, [](char c) { return static_cast<unsigned char>(c) <= 0x20 || c == 0x7F; });
}

// GitHub answers 404 for a private (or not yet created) repository and for a repository without
// releases. Neither is worth a message. borealis only reports the status in its message text.
bool is_not_found(const borealis::update::Result& result) {
    return result.message.find("HTTP 404") != std::string::npos;
}

void apply(const borealis::update::Result& result) {
    using borealis::update::Status;
    switch (result.status) {
    case Status::UpdateAvailable:
        sLatestVersion = strip_v(result.latest.tagName);
        // The URL comes from the network and goes to SDL_OpenURL: only an https page, nothing that
        // could launch a local file or another scheme handler (release_url() falls back otherwise).
        sReleaseUrl    = is_https_url(result.latest.htmlUrl) ? result.latest.htmlUrl : std::string();
        sAssets        = result.latest.assets;
        set_state(State::Available);
        return;
    case Status::UpToDate:
        set_state(State::UpToDate);
        return;
    case Status::Disabled:
        set_state(State::Quiet);
        return;
    case Status::Failed:
        if (is_not_found(result)) {
            set_state(State::Quiet);
            return;
        }
        std::fprintf(stderr, "mppm: update check: %s\n", result.message.c_str());
        set_state(State::Failed);
        return;
    }
}

// MPPM_UPDATE_MOCK (see the header). Returns true when the mock handled the check.
bool apply_mock() {
    const char* mock = std::getenv("MPPM_UPDATE_MOCK");
    if (mock == nullptr || mock[0] == '\0') {
        return false;
    }
    const std::string_view value = mock;
    borealis::update::Result result;
    if (value == "checking") {
        set_state(State::Checking);
        return true;
    }
    if (value == "uptodate") {
        result.status = borealis::update::Status::UpToDate;
    } else if (value.starts_with("available")) {
        result.status         = borealis::update::Status::UpdateAvailable;
        result.latest.tagName = value.size() > 10 ? std::string(value.substr(10)) : "v0.4.0";
        result.latest.htmlUrl = std::string(branding::kReleasesUrl) + "/latest";
    } else if (value == "404") {
        result.message = "GitHub returned HTTP 404";
    } else {
        result.message = "mocked failure";
    }
    apply(result);
    return true;
}

} // namespace

Manager manager() {
    static const Manager sManager = [] {
        if (started_by_recomplauncher()) {
            return Manager::RecompLauncher;
        }
#if defined(__linux__) && !defined(__ANDROID__)
        // Every Flatpak sandbox has this file (flatpak-metadata(5)).
        std::error_code ec;
        if (std::filesystem::exists("/.flatpak-info", ec)) {
            return Manager::Flatpak;
        }
#endif
#if !MPPM_SELF_UPDATE
        return Manager::Package;
#else
        return Manager::None;
#endif
    }();
    return sManager;
}

bool managed() {
    return manager() != Manager::None;
}

void begin(bool force) {
    // Someone else installs and updates the game: no check at all, not even "Check Now".
    if (managed()) {
        return;
    }
    if (sTask) {
        return; // one request at a time
    }
    // The first-run screen asks for consent (Check for Updates): until it has been answered
    // (interface.presetChosen), only an explicit "Check Now" may contact GitHub.
    if (!force && (sStarted || !settings().interface.checkForUpdates.get() ||
                      !settings().interface.presetChosen.get()))
    {
        return;
    }
    sStarted = true;
    sLatestVersion.clear();
    sReleaseUrl.clear();
    sAssets.clear();
    if (apply_mock()) {
        return;
    }
    borealis::update::Options options;
    options.currentVersion = branding::kVersion;
    // releases/latest never names a prerelease, so someone testing one would not hear of the next.
    options.includePrereleases = update_core::is_prerelease_version(branding::kVersion);
    sTask = borealis::update::check_latest_github_release(kAppInfo, options);
    set_state(State::Checking);
}

void poll() {
    if (!sTask || !sTask.ready()) {
        return;
    }
    std::optional<borealis::update::Result> result;
    try {
        result = sTask.try_take();
    } catch (const std::exception& e) {
        result.emplace();
        result->message = e.what();
    } catch (...) {
        result.emplace();
        result->message = "unknown error";
    }
    sTask = {};
    if (result) {
        apply(*result);
    } else {
        set_state(State::Failed);
    }
}

State state() {
    return sState;
}

const std::string& latest_version() {
    return sLatestVersion;
}

std::string release_url() {
    if (!sReleaseUrl.empty()) {
        return sReleaseUrl;
    }
    return std::string(branding::kReleasesUrl) + "/latest";
}

std::optional<Asset> find_asset(std::string_view name) {
    const std::string prefix = fmt::format("{}/download/v{}/", branding::kReleasesUrl, sLatestVersion);
    for (const auto& asset : sAssets) {
        if (!name.empty() && asset.name == name && asset.browserDownloadUrl == prefix + asset.name) {
            return Asset{asset.browserDownloadUrl, asset.digest};
        }
    }
    return std::nullopt;
}

bool open_release() {
    const std::string url = release_url();
    if (!is_https_url(url)) {
        std::fprintf(stderr, "mppm: refusing to open %s\n", url.c_str());
        return false;
    }
    if (!SDL_OpenURL(url.c_str())) {
        std::fprintf(stderr, "mppm: could not open %s: %s\n", url.c_str(), SDL_GetError());
        return false;
    }
    return true;
}

std::string summary() {
    switch (manager()) {
    case Manager::RecompLauncher:
        return fmt::format("RecompLauncher keeps {} up to date.", branding::kProductName);
    case Manager::Flatpak:
        return fmt::format("Flatpak keeps {} up to date.", branding::kProductName);
    case Manager::Package:
        return fmt::format("{} is kept up to date by the package it came in.", branding::kProductName);
    case Manager::None:
        break;
    }
    switch (sState) {
    case State::Idle:
        return {};
    case State::Checking:
        return "Checking for updates...";
    case State::UpToDate:
        return fmt::format("You're up to date (v{}).", strip_v(branding::kVersion));
    case State::Available:
        return fmt::format("{} v{} is available.", branding::kProductName, sLatestVersion);
    case State::Failed:
    case State::Quiet:
        // Quiet stays silent in the start menu; asked explicitly, the honest answer is this.
        return "Couldn't reach GitHub. Try again later.";
    }
    return {};
}

unsigned generation() {
    return sGeneration;
}

} // namespace mppm::launcher::update_check
