#include "livesplit.hpp"

#include "livesplit_core.hpp"
#include "settings.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

namespace mppm::speedrun::livesplit {
namespace {

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNoSocket = INVALID_SOCKET;
void close_socket(Socket s) { closesocket(s); }
#else
using Socket = int;
constexpr Socket kNoSocket = -1;
void close_socket(Socket s) { ::close(s); }
#endif

constexpr uint16_t kDefaultPort = 16834;
constexpr auto kRetryEvery = std::chrono::seconds(3);
constexpr size_t kMaxQueued = 256; // while disconnected only the newest commands are worth keeping

// Shared between the game thread and the worker, under sMutex.
std::mutex sMutex;
std::condition_variable sWake;
std::deque<std::string> sQueue;
std::string sHost;
uint16_t sPort = 0;
uint64_t sTarget = 0; // bumped when the address changes or the feature turns off
bool sStop = false;
std::thread sThread;

std::atomic<Status> sStatus{Status::Off};
std::atomic<bool> sConnectedEdge{false}; // the worker connected: the feed resends the run

LiveSplitFeed sFeed;
std::string sAddress; // the setting as last applied (game thread)
bool sOn = false;

Socket connect_to(const std::string& host, uint16_t port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* list = nullptr;
    const std::string service = std::to_string(port);
    if (getaddrinfo(host.c_str(), service.c_str(), &hints, &list) != 0 || list == nullptr) {
        return kNoSocket;
    }
    Socket s = kNoSocket;
    for (addrinfo* ai = list; ai != nullptr; ai = ai->ai_next) {
        s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == kNoSocket) {
            continue;
        }
        if (::connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen)) == 0) {
            break;
        }
        close_socket(s);
        s = kNoSocket;
    }
    freeaddrinfo(list);
    if (s != kNoSocket) {
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
#if defined(__APPLE__)
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
    }
    return s;
}

bool send_all(Socket s, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
#if defined(_WIN32)
        const int n = ::send(s, data.data() + sent, static_cast<int>(data.size() - sent), 0);
#elif defined(MSG_NOSIGNAL)
        const ssize_t n = ::send(s, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
#else
        const ssize_t n = ::send(s, data.data() + sent, data.size() - sent, 0);
#endif
        if (n <= 0) {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

void worker() {
#if defined(_WIN32)
    WSADATA wsa;
    const bool wsaOk = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#endif
    Socket sock = kNoSocket;
    uint64_t connectedTarget = 0;
    std::unique_lock lock(sMutex);
    while (!sStop) {
        const uint64_t target = sTarget;
        if (sock != kNoSocket && connectedTarget != target) {
            close_socket(sock);
            sock = kNoSocket;
        }
        if (sHost.empty()) { // off
            sStatus = Status::Off;
            sWake.wait(lock, [&] { return sStop || sTarget != target; });
            continue;
        }
        if (sock == kNoSocket) {
            sStatus = Status::Connecting;
            const std::string host = sHost;
            const uint16_t port = sPort;
            lock.unlock();
            Socket s = connect_to(host, port);
            lock.lock();
            if (s == kNoSocket) {
                sWake.wait_for(lock, kRetryEvery, [&] { return sStop || sTarget != target; });
                continue;
            }
            if (sTarget != target) {
                close_socket(s);
                continue;
            }
            std::fprintf(stderr, "speedrun: connected to LiveSplit at %s:%u\n", host.c_str(), port);
            sock = s;
            connectedTarget = target;
            sQueue.clear(); // the feed resends the run in progress
            sStatus = Status::Connected;
            sConnectedEdge = true;
        }
        sWake.wait(lock, [&] { return sStop || sTarget != target || !sQueue.empty(); });
        if (sStop || sTarget != target) {
            continue;
        }
        std::string batch;
        while (!sQueue.empty()) {
            batch += sQueue.front();
            batch += "\r\n";
            sQueue.pop_front();
        }
        lock.unlock();
        const bool ok = send_all(sock, batch);
        lock.lock();
        if (!ok) {
            std::fprintf(stderr, "speedrun: lost the connection to LiveSplit; retrying\n");
            close_socket(sock);
            sock = kNoSocket;
            sStatus = Status::Connecting;
            sWake.wait_for(lock, kRetryEvery, [&] { return sStop || sTarget != target; });
        }
    }
    if (sock != kNoSocket) {
        close_socket(sock);
    }
    sStatus = Status::Off;
#if defined(_WIN32)
    if (wsaOk) {
        WSACleanup();
    }
#endif
}

void set_target(std::string host, uint16_t port) {
    {
        std::lock_guard lock(sMutex);
        sHost = std::move(host);
        sPort = port;
        ++sTarget;
        sQueue.clear();
        if (!sThread.joinable() && !sHost.empty()) {
            sStop = false;
            sThread = std::thread(worker);
        }
    }
    sWake.notify_all();
}

} // namespace

bool parse_address(std::string_view text, std::string& host, uint16_t& port) {
    const auto first = text.find_first_not_of(" \t");
    text = first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") - first + 1);
    host = "localhost";
    port = kDefaultPort;
    if (text.empty()) {
        return true;
    }
    std::string_view h = text;
    // "[::1]:16834", "host:16834", "host"; a bare IPv6 address has more than one colon.
    if (text.front() == '[') {
        const auto close = text.find(']');
        if (close == std::string_view::npos) {
            return false;
        }
        h = text.substr(1, close - 1);
        text.remove_prefix(close + 1);
        if (!text.empty() && text.front() != ':') {
            return false;
        }
    } else if (const auto colon = text.rfind(':'); colon != std::string_view::npos && text.find(':') == colon) {
        h = text.substr(0, colon);
        text.remove_prefix(colon);
    } else {
        text = {};
    }
    if (!text.empty()) { // ":port"
        text.remove_prefix(1);
        if (text.empty() || text.size() > 5) {
            return false;
        }
        unsigned v = 0;
        for (const char c : text) {
            if (c < '0' || c > '9') {
                return false;
            }
            v = v * 10 + static_cast<unsigned>(c - '0');
        }
        if (v == 0 || v > 65535) {
            return false;
        }
        port = static_cast<uint16_t>(v);
    }
    if (h.empty()) {
        return false;
    }
    host = std::string(h);
    return true;
}

void update(const Timer& timer, Ms now) {
    const auto& s = settings().interface;
    const bool on = s.speedrunTimer.get() && s.speedrunLiveSplit.get();
    const std::string& address = s.speedrunLiveSplitAddress.get();
    if (on != sOn || (on && address != sAddress)) {
        sOn = on;
        sAddress = address;
        std::string host;
        uint16_t port = 0;
        if (on && parse_address(address, host, port)) {
            set_target(std::move(host), port);
        } else {
            if (on) {
                std::fprintf(stderr, "speedrun: LiveSplit address '%s' is not host:port\n", address.c_str());
            }
            set_target({}, 0);
        }
        sFeed = {};
    }
    if (!on) {
        return;
    }
    if (sConnectedEdge.exchange(false)) {
        sFeed.resync();
    }
    auto commands = sFeed.update(timer, now);
    if (commands.empty() || sStatus.load() != Status::Connected) {
        return;
    }
    {
        std::lock_guard lock(sMutex);
        for (auto& c : commands) {
            sQueue.push_back(std::move(c));
        }
        while (sQueue.size() > kMaxQueued) {
            sQueue.pop_front();
        }
    }
    sWake.notify_all();
}

Status status() {
    return sOn ? sStatus.load() : Status::Off;
}

std::string address() {
    std::string host;
    uint16_t port = 0;
    if (!parse_address(settings().interface.speedrunLiveSplitAddress.get(), host, port)) {
        return {};
    }
    return (host.find(':') != std::string::npos ? "[" + host + "]" : host) + ":" + std::to_string(port);
}

void shutdown() {
    {
        std::lock_guard lock(sMutex);
        sStop = true;
    }
    sWake.notify_all();
    if (sThread.joinable()) {
        sThread.join();
    }
}

} // namespace mppm::speedrun::livesplit
