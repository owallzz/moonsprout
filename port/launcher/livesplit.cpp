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
#include <sys/time.h>
#include <unistd.h>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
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

constexpr auto kRetryEvery = std::chrono::seconds(3);
constexpr auto kConnectTimeout = std::chrono::milliseconds(1500);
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
// Set (under sMutex) when the target changes or shutdown starts: a connect in progress stops trying
// the host's other addresses. The worker clears it, under sMutex, before each connect.
std::atomic<bool> sCancelConnect{false};

LiveSplitFeed sFeed;
std::string sAddress; // the setting as last applied (game thread)
bool sOn = false;

// A connect that gives up after kConnectTimeout, so a switched-off LiveSplit or an unreachable host
// never holds the worker (and shutdown, which joins it) for the OS's own SYN retries.
bool connect_with_timeout(Socket s, const sockaddr* addr, int len) {
#if defined(_WIN32)
    u_long nonBlocking = 1;
    ioctlsocket(s, FIONBIO, &nonBlocking);
    bool ok = ::connect(s, addr, len) == 0;
    if (!ok && WSAGetLastError() == WSAEWOULDBLOCK) {
        fd_set writable, failed;
        FD_ZERO(&writable);
        FD_ZERO(&failed);
        FD_SET(s, &writable);
        FD_SET(s, &failed);
        timeval tv{static_cast<long>(kConnectTimeout.count() / 1000), static_cast<long>(kConnectTimeout.count() % 1000 * 1000)};
        ok = ::select(0, nullptr, &writable, &failed, &tv) == 1 && FD_ISSET(s, &writable);
    }
    nonBlocking = 0;
    ioctlsocket(s, FIONBIO, &nonBlocking);
#else
    const int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, flags | O_NONBLOCK);
    bool ok = ::connect(s, addr, static_cast<socklen_t>(len)) == 0;
    if (!ok && errno == EINPROGRESS) {
        pollfd pfd{s, POLLOUT, 0};
        ok = ::poll(&pfd, 1, static_cast<int>(kConnectTimeout.count())) == 1 && (pfd.revents & POLLOUT) != 0;
    }
    fcntl(s, F_SETFL, flags);
#endif
    if (ok) {
        int error = 0;
        socklen_t size = sizeof error;
        ok = getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == 0 && error == 0;
    }
    return ok;
}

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
    for (addrinfo* ai = list; ai != nullptr && !sCancelConnect.load(); ai = ai->ai_next) {
        s = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == kNoSocket) {
            continue;
        }
        if (connect_with_timeout(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen))) {
            break;
        }
        close_socket(s);
        s = kNoSocket;
    }
    freeaddrinfo(list);
    if (s != kNoSocket) {
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&one), sizeof one);
        // A send never blocks the worker (and shutdown, which joins it) for long.
#if defined(_WIN32)
        const DWORD timeoutMs = static_cast<DWORD>(kConnectTimeout.count());
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof timeoutMs);
#else
        const timeval timeout{static_cast<time_t>(kConnectTimeout.count() / 1000),
            static_cast<suseconds_t>(kConnectTimeout.count() % 1000 * 1000)};
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
#endif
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
#if !defined(_WIN32)
            if (n < 0 && errno == EINTR) {
                continue;
            }
#endif
            return false; // an error, or SO_SNDTIMEO ran out: LiveSplit stopped reading
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

// Whether the peer closed the connection. LiveSplit Server sends nothing back for the commands used
// here, so a readable socket means end of stream or an error; any stray bytes are read and dropped.
bool peer_closed(Socket s) {
#if defined(_WIN32)
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(s, &readable);
    timeval tv{0, 0};
    if (::select(0, &readable, nullptr, nullptr, &tv) != 1) {
        return false;
    }
#else
    pollfd pfd{s, POLLIN, 0};
    if (::poll(&pfd, 1, 0) != 1) {
        return false;
    }
    if ((pfd.revents & (POLLERR | POLLHUP)) != 0 && (pfd.revents & POLLIN) == 0) {
        return true;
    }
#endif
    char buffer[512];
    const auto n = ::recv(s, buffer, sizeof buffer, 0);
    return n <= 0;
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
            sCancelConnect = false;
            lock.unlock();
            Socket s = connect_to(host, port);
            lock.lock();
            if (s == kNoSocket) {
                sWake.wait_for(lock, kRetryEvery, [&] { return sStop || sTarget != target; });
                continue;
            }
            if (sStop || sTarget != target) {
                close_socket(s);
                continue;
            }
            std::fprintf(stderr, "speedrun: connected to LiveSplit at %s:%u\n", host.c_str(), port);
            sock = s;
            connectedTarget = target;
            sQueue.clear(); // the feed resends the run in progress
            // The edge first: the game thread queues nothing for this connection before it has
            // seen it and resent the run from its start.
            sConnectedEdge = true;
            sStatus = Status::Connected;
        }
        // Wake each second while idle to notice LiveSplit closing the connection.
        if (!sWake.wait_for(lock, std::chrono::seconds(1),
                [&] { return sStop || sTarget != target || !sQueue.empty(); })) {
            if (peer_closed(sock)) {
                std::fprintf(stderr, "speedrun: LiveSplit closed the connection; retrying\n");
                close_socket(sock);
                sock = kNoSocket;
                sStatus = Status::Connecting;
                sWake.wait_for(lock, kRetryEvery, [&] { return sStop || sTarget != target; });
            }
            continue;
        }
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
        // Nothing is sent to the new target until the worker has connected to it.
        sStatus = sHost.empty() ? Status::Off : Status::Connecting;
        sConnectedEdge = false;
        sCancelConnect = true;
        if (!sThread.joinable() && !sHost.empty()) {
            sStop = false;
            sThread = std::thread(worker);
        }
    }
    sWake.notify_all();
}

} // namespace

void update(const Timer& timer, Ms now) {
    const auto& s = settings().interface;
    const bool on = s.speedrunTimer.get() && s.speedrunLiveSplit.get();
    const std::string& address = s.speedrunLiveSplitAddress.get();
    if (on != sOn || (on && address != sAddress)) {
        sOn = on;
        sAddress = address;
        std::string host;
        uint16_t port = 0;
        if (on && parse_livesplit_address(address, host, port)) {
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
    // The worker raises the edge before it reports Connected, so a connection is always resynced
    // before anything is queued for it; while not connected the feed runs on and drops its commands.
    const bool connected = sStatus.load() == Status::Connected;
    if (connected && sConnectedEdge.exchange(false)) {
        sFeed.resync();
    }
    auto commands = sFeed.update(timer, now);
    if (commands.empty() || !connected) {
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
    if (!parse_livesplit_address(settings().interface.speedrunLiveSplitAddress.get(), host, port)) {
        return {};
    }
    return (host.find(':') != std::string::npos ? "[" + host + "]" : host) + ":" + std::to_string(port);
}

void shutdown() {
    {
        std::lock_guard lock(sMutex);
        sStop = true;
        sCancelConnect = true;
    }
    sWake.notify_all();
    if (sThread.joinable()) {
        sThread.join();
    }
}

} // namespace mppm::speedrun::livesplit
