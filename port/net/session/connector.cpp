// M5.3b connector (see connector.hpp).
#include "connector.hpp"
#include "wire.hpp"

#include <cstdio>

namespace mppm::session {

namespace {
constexpr int64_t kAttemptNs = 1500000000LL;
constexpr int64_t kTimeoutNs = 20000000000LL;
// The ICE fallback starts when the first agent has no connection this long after it started.
constexpr int64_t kIceFallbackNs = 6000000000LL;
// Data prefix of the signals of the second (TURN fallback) ICE agent.
const std::string kGen1 = "#1 ";

std::string with_gen(int gen, const std::string& data) { return gen ? kGen1 + data : data; }

// Splits off the generation prefix: 1 for "#1 ...", else 0.
int split_gen(const std::string& data, std::string& rest)
{
	if (data.compare(0, kGen1.size(), kGen1) == 0) {
		rest = data.substr(kGen1.size());
		return 1;
	}
	rest = data;
	return 0;
}

std::vector<std::string> split(const std::string& s, char sep)
{
	std::vector<std::string> out;
	size_t i = 0;
	while (i <= s.size()) {
		size_t j = s.find(sep, i);
		if (j == std::string::npos) j = s.size();
		if (j > i) out.push_back(s.substr(i, j - i));
		i = j + 1;
	}
	return out;
}
} // namespace

const char* net_mode_name(NetMode m)
{
	switch (m) {
	case NetMode::Direct: return "direct";
	case NetMode::Ice: return "ice";
	case NetMode::Relay: return "relay";
	default: return "auto";
	}
}

bool parse_net_mode(const std::string& s, NetMode& out)
{
	if (s == "auto") out = NetMode::Auto;
	else if (s == "direct") out = NetMode::Direct;
	else if (s == "ice") out = NetMode::Ice;
	else if (s == "relay") out = NetMode::Relay;
	else return false;
	return true;
}

Connector::Connector(net::Transport& t, NetMode mode, bool host, uint32_t self, SignalFn signal, LogFn log)
    : m_t(t), m_mode(mode), m_effective(mode), m_host(host), m_self(self), m_signal(std::move(signal)), m_log(std::move(log))
{
}

void Connector::set_lobby(const std::vector<net::IceServer>& ice, const net::RelayInfo& relay)
{
	m_ice          = ice;
	m_relay        = relay;
	m_relayOffered = !relay.ipPort.empty();
	if (m_mode == NetMode::Auto) {
		if (!m_ice.empty()) m_effective = NetMode::Ice;
		else m_effective = NetMode::Auto; // direct, then the relay when offered
	}
}

void Connector::host_created(int64_t now)
{
	(void)now;
	// The host always registers with the builtin relay when one is offered (D6).
	if (m_relayOffered) m_t.relay_register(m_relay.ipPort, m_relay.token);
}

void Connector::member_joined(uint32_t member, int64_t now)
{
	(void)now;
	if (m_effective == NetMode::Ice || m_effective == NetMode::Relay) return;
	std::string list;
	for (const std::string& a : m_t.local_addresses()) list += (list.empty() ? "" : ";") + a;
	m_signal(member, "addr", "direct " + list);
}

void Connector::member_left(uint32_t member)
{
	for (auto it = m_icePeers.begin(); it != m_icePeers.end();) {
		if (it->second == member) {
			// An agent that never carried a connection is released here (the host core disconnects
			// the ones that did); otherwise it would hold its socket and agent id until the lobby ends.
			if (!m_links.count(it->first)) m_t.reset(it->first);
			m_iceGen.erase(it->first);
			it = m_icePeers.erase(it);
		} else {
			++it;
		}
	}
}

void Connector::client_joined(int64_t now)
{
	m_joined   = true;
	m_joinedAt = now;
	start_client_path(now);
}

bool Connector::has_turn() const
{
	for (const net::IceServer& s : m_ice)
		if (s.url.rfind("turn:", 0) == 0) return true;
	return false;
}

int Connector::client_ice_gen(uint32_t peer) const
{
	if (!peer) return -1;
	for (int g = 0; g < 2; ++g)
		if (m_iceAgent[g] == peer) return g;
	return -1;
}

void Connector::start_ice_client(int gen)
{
	const uint32_t peer = m_t.ice_create(true, m_self, gen == 1);
	if (!peer) {
		m_log("ice: could not create an agent");
		m_iceFailed[gen] = true;
		return;
	}
	m_iceAgent[gen] = peer;
	m_signal(0, "desc", with_gen(gen, m_t.ice_local_description(peer)));
	m_t.ice_gather(peer);
}

void Connector::start_ice_fallback(int64_t now)
{
	m_iceFallback = true;
	const char* why = m_iceFailed[0] ? "failed" : "has no connection after 6 s";
	if (m_mode == NetMode::Auto && m_relayOffered) {
		// The builtin relay, alongside the ICE agent: the first connection wins.
		m_log(std::string("ice: ") + why + ", trying the relay as well");
		if (!m_relayPort.empty()) {
			if (!m_attemptPeer) {
				m_attemptPeer = m_t.connect(m_relayPort, m_self);
				m_attemptAt   = now;
			}
		} else {
			m_relayPending = true;
			m_t.relay_register(m_relay.ipPort, m_relay.token);
		}
	} else if (has_turn()) {
		// A second agent that offers only its TURN relay candidates, so the host checks the relay path
		// first and a NAT that let no direct pair through cannot hold it up.
		m_log(std::string("ice: ") + why + ", trying a TURN relay agent as well");
		start_ice_client(1);
	} else {
		m_log(std::string("ice: ") + why + "; the lobby server offers no relay to fall back to");
	}
}

void Connector::start_client_path(int64_t now)
{
	(void)now;
	switch (m_effective) {
	case NetMode::Ice:
		m_iceStartAt = now;
		start_ice_client(0);
		break;
	case NetMode::Relay:
		if (!m_relayOffered) {
			m_log("relay: the lobby server offers no relay");
			break;
		}
		m_relayPending = true;
		m_t.relay_register(m_relay.ipPort, m_relay.token);
		break;
	default:
		// Direct (and auto): wait for the host's "addr direct" signal; with a relay offered, register
		// now so the public address and the relay port are known when the direct addresses fail.
		if (m_effective == NetMode::Auto && m_relayOffered) m_t.relay_register(m_relay.ipPort, m_relay.token);
		break;
	}
}

void Connector::try_next_attempt(int64_t now)
{
	if (m_attemptPeer) {
		m_t.reset(m_attemptPeer);
		m_attemptPeer = 0;
	}
	if (m_next < m_attempts.size()) {
		const Attempt& a = m_attempts[m_next++];
		if (a.punch) m_t.punch(a.addr, 10);
		m_attemptPeer = m_t.connect(a.addr, m_self);
		m_attemptAt   = now;
		return;
	}
	m_directDone = true;
	if (m_effective == NetMode::Auto && m_relayOffered) {
		m_relayPending = true;
		if (!m_relayPort.empty()) {
			m_attemptPeer = m_t.connect(m_relayPort, m_self);
			m_attemptAt   = now;
			m_relayPending = false;
		}
	}
}

void Connector::on_signal(uint32_t from, const std::string& kind, const std::string& data, int64_t now)
{
	if (m_host) {
		if (kind == "desc" || kind == "cand" || kind == "done") {
			// One agent per member and generation (at most two per member).
			std::string body;
			const int gen = split_gen(data, body);
			uint32_t peer = 0;
			for (const auto& [p, m] : m_icePeers) {
				auto g = m_iceGen.find(p);
				if (m == from && g != m_iceGen.end() && g->second == gen) peer = p;
			}
			if (kind == "desc") {
				if (!peer) {
					peer = m_t.ice_create(false, from);
					if (!peer) return;
					m_icePeers[peer] = from;
					m_iceGen[peer]   = gen;
				}
				m_t.ice_set_remote_description(peer, body);
				m_signal(from, "desc", with_gen(gen, m_t.ice_local_description(peer)));
				m_t.ice_gather(peer);
			} else if (peer) {
				if (kind == "cand") m_t.ice_add_remote_candidate(peer, body);
				else m_t.ice_set_remote_gathering_done(peer);
			}
		} else if (kind == "addr" && data.rfind("public ", 0) == 0) {
			// A client behind NAT: punch towards its public address, answer with ours. Once per member
			// (section 10: a member cannot make the host send datagrams to addresses of its choosing
			// over and over).
			if (!m_punched.insert(from).second) return;
			m_t.punch(data.substr(7), 10);
			if (!m_publicAddr.empty()) m_signal(from, "addr", "public " + m_publicAddr);
		}
		return;
	}
	// Client (only the host signals us).
	if (from != 0) return;
	if (kind == "addr" && data.rfind("direct ", 0) == 0) {
		if (m_haveHostAddrs || m_connectedPeer) return;
		m_haveHostAddrs = true;
		for (const std::string& a : split(data.substr(7), ';')) m_attempts.push_back({ a, false });
		if (m_effective == NetMode::Direct || m_effective == NetMode::Auto) try_next_attempt(now);
	} else if (kind == "addr" && data.rfind("public ", 0) == 0) {
		if (!m_connectedPeer) m_attempts.push_back({ data.substr(7), true });
		if (m_directDone && !m_connectedPeer && !m_attemptPeer) try_next_attempt(now);
	} else if (kind == "desc" || kind == "cand" || kind == "done") {
		std::string body;
		const uint32_t peer = m_iceAgent[split_gen(data, body)];
		if (!peer) return;
		if (kind == "desc") m_t.ice_set_remote_description(peer, body);
		else if (kind == "cand") m_t.ice_add_remote_candidate(peer, body);
		else m_t.ice_set_remote_gathering_done(peer);
	}
}

void Connector::on_event(const net::Event& e, int64_t now)
{
	using K = net::Event::Kind;
	switch (e.kind) {
	case K::IceCandidate:
	case K::IceGatheringDone: {
		uint32_t to = 0;
		int gen     = 0;
		if (m_host) {
			auto it = m_icePeers.find(e.peer);
			if (it == m_icePeers.end()) return;
			to       = it->second;
			auto g   = m_iceGen.find(e.peer);
			gen      = g == m_iceGen.end() ? 0 : g->second;
		} else {
			gen = client_ice_gen(e.peer);
			if (gen < 0) return; // an agent released meanwhile
		}
		if (e.kind == K::IceCandidate) m_signal(to, "cand", with_gen(gen, e.text));
		else m_signal(to, "done", with_gen(gen, ""));
		break;
	}
	case K::IceState:
		if (e.text == "failed") {
			m_log("ice: connection failed for peer " + std::to_string(e.peer));
			if (m_host) {
				// Release the failed agent unless it carries a connection (its Disconnected does that).
				if (!m_links.count(e.peer) && m_icePeers.erase(e.peer)) {
					m_iceGen.erase(e.peer);
					m_t.reset(e.peer);
				}
			} else {
				const int gen = client_ice_gen(e.peer);
				if (gen >= 0 && !m_links.count(e.peer)) {
					m_t.reset(e.peer);
					m_iceAgent[gen]  = 0;
					m_iceFailed[gen] = true; // tick() starts the fallback when it was the first agent
				}
			}
		}
		break;
	case K::RelayRegistered:
		m_publicAddr = e.aux;
		if (e.text != "host") {
			m_relayPort = e.text;
			if (!m_host && !m_connectedPeer) {
				if (m_effective == NetMode::Auto && !m_publicAddr.empty()) m_signal(0, "addr", "public " + m_publicAddr);
				if (m_relayPending && !m_attemptPeer) {
					m_relayPending = false;
					m_attemptPeer  = m_t.connect(m_relayPort, m_self);
					m_attemptAt    = now;
				}
			}
		}
		break;
	case K::RelayFailed:
		m_log("relay: registration failed: " + e.text);
		break;
	case K::Connected: {
		net::PeerStats st;
		uint8_t link = wire::kLinkDirect;
		std::string remote;
		if (m_t.stats(e.peer, st)) {
			link   = st.link == net::Link::Ice ? wire::kLinkIce : st.link == net::Link::Relay ? wire::kLinkRelay : wire::kLinkDirect;
			remote = st.remote;
		}
		if (!m_host) {
			if (m_connectedPeer) {
				if (e.peer != m_connectedPeer) m_t.reset(e.peer); // a late attempt: keep the first connection
				return;
			}
			m_connectedPeer = e.peer;
			m_everConnected = true;
			if (m_attemptPeer && m_attemptPeer != e.peer) m_t.reset(m_attemptPeer);
			m_attemptPeer = 0;
			m_relayPending = false;
			// The other paths lose: release their agents (the host releases its side when they fail).
			for (uint32_t& a : m_iceAgent) {
				if (a && a != e.peer) m_t.reset(a);
				if (a != e.peer) a = 0;
			}
		}
		m_links[e.peer] = link;
		m_lastLink      = link_name(e.peer);
		const uint32_t member = m_host ? e.connectData : 0;
		m_log("peer " + std::to_string(member) + " connected link=" + link_name(e.peer) + " remote=" + (remote.empty() ? "?" : remote));
		break;
	}
	case K::Disconnected:
		if (!m_host && e.peer == m_attemptPeer) {
			m_attemptPeer = 0; // the attempt failed: the next one starts in tick()
		}
		if (!m_host) {
			const int gen = client_ice_gen(e.peer);
			if (gen >= 0) {
				m_iceAgent[gen] = 0;
				if (e.peer != m_connectedPeer) m_iceFailed[gen] = true;
			}
		}
		if (e.peer == m_connectedPeer) m_connectedPeer = 0;
		m_links.erase(e.peer);
		break;
	default:
		break;
	}
}

void Connector::tick(int64_t now)
{
	if (m_host || !m_joined || m_connectedPeer || m_everConnected || m_timedOut) return;
	if (now - m_joinedAt > kTimeoutNs) {
		m_timedOut = true;
		if (m_attemptPeer) m_t.reset(m_attemptPeer);
		m_attemptPeer = 0;
		for (uint32_t& a : m_iceAgent) {
			if (a) m_t.reset(a);
			a = 0;
		}
		m_log("could not connect to the host within 20 s");
		return;
	}
	if (m_effective == NetMode::Ice && !m_iceFallback && (m_iceFailed[0] || now - m_iceStartAt > kIceFallbackNs))
		start_ice_fallback(now);
	const bool directish = m_effective == NetMode::Direct || m_effective == NetMode::Auto;
	if (directish && m_haveHostAddrs && (!m_attemptPeer || now - m_attemptAt > kAttemptNs) && (!m_directDone || m_next < m_attempts.size()))
		try_next_attempt(now);
}

const char* Connector::link_name(uint32_t peer) const
{
	switch (link_kind(peer)) {
	case wire::kLinkIce: return "ice";
	case wire::kLinkRelay: return "relay";
	default: return "direct";
	}
}

uint8_t Connector::link_kind(uint32_t peer) const
{
	auto it = m_links.find(peer);
	return it == m_links.end() ? (uint8_t)wire::kLinkUnknown : it->second;
}

} // namespace mppm::session
