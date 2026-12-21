#pragma once
// Seeded randomizer (docs/RANDOMIZER.md): the random number generator. Our own code, so a seed gives
// the same numbers on every compiler, standard library and CPU: splitmix64 seeds xoshiro256**, and
// below() / shuffle() never use std:: distributions (their results differ between libraries).

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace mppm::rando {

// splitmix64 (Steele, Lea, Flood 2014; public domain reference by Vigna).
struct SplitMix64 {
	uint64_t state;
	explicit SplitMix64(uint64_t seed) : state(seed) { }
	uint64_t next()
	{
		uint64_t z = (state += 0x9e3779b97f4a7c15ull);
		z          = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
		z          = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
		return z ^ (z >> 31);
	}
};

// xoshiro256** 1.0 (Blackman, Vigna 2018; public domain reference).
class Rng {
public:
	// One independent stream per (seed, stream): treasures and layouts draw from their own streams,
	// so turning one option on or off never changes what the other one does.
	explicit Rng(uint64_t seed, uint64_t stream = 0)
	{
		SplitMix64 sm(seed ^ (stream * 0xd1342543de82ef95ull));
		for (uint64_t& w : s) w = sm.next();
	}

	// A generator with this exact state (the reference test vectors use {1, 2, 3, 4}).
	static Rng from_state(uint64_t a, uint64_t b, uint64_t c, uint64_t d)
	{
		Rng r(0);
		r.s[0] = a;
		r.s[1] = b;
		r.s[2] = c;
		r.s[3] = d;
		return r;
	}

	uint64_t next()
	{
		const uint64_t result = rotl(s[1] * 5, 7) * 9;
		const uint64_t t      = s[1] << 17;
		s[2] ^= s[0];
		s[3] ^= s[1];
		s[1] ^= s[2];
		s[0] ^= s[3];
		s[2] ^= t;
		s[3] = rotl(s[3], 45);
		return result;
	}

	// Uniform in [0, n) without modulo bias (rejection). n == 0 gives 0.
	uint64_t below(uint64_t n)
	{
		if (n <= 1) return 0;
		const uint64_t threshold = (0 - n) % n; // 2^64 mod n
		for (;;) {
			const uint64_t r = next();
			if (r >= threshold) return r % n;
		}
	}

	// Fisher-Yates, from the back.
	template <typename T>
	void shuffle(std::vector<T>& v)
	{
		for (size_t i = v.size(); i > 1; i--) {
			const size_t j = static_cast<size_t>(below(i));
			std::swap(v[i - 1], v[j]);
		}
	}

private:
	static uint64_t rotl(uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }
	uint64_t s[4];
};

} // namespace mppm::rando
