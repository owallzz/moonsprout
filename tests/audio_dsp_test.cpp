// Self-test for port/audio/dsp_fx.h (oscillators, voice filters, FX lines). Exit status 0 on pass.
// `ninja -C build-pc audio_dsp_test`, then run it (also registered with ctest, label unit).
#include "audio/dsp_fx.h"

#include <cmath>
#include <cstdio>

namespace {
int g_failures = 0;
void check(bool ok, const char* what)
{
	std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok) {
		g_failures++;
	}
}
bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
} // namespace

int main()
{
	using namespace p2dsp;
	HarmonicTable harm;
	harm.evolve();

	// Oscillators: pitch 0x1000 steps the 16-bit phase by 0x800, a 32-sample period (1 kHz at 32 kHz).
	{
		float buf[64];
		uint16_t phase = 0;
		renderOsc(kOscSquare50, 0x1000, phase, harm, buf, 64);
		check(buf[0] == 0.5f && buf[15] == 0.5f && buf[16] == -0.5f && buf[31] == -0.5f && buf[32] == 0.5f, "square 50% has a 32-sample period");
		check(phase == 0, "phase wraps after two periods");
		phase = 0;
		renderOsc(kOscSquare25, 0x1000, phase, harm, buf, 32);
		check(buf[7] == 0.5f && buf[8] == -0.5f, "square 25% duty");
		phase = 0;
		renderOsc(kOscSine, 0x1000, phase, harm, buf, 32);
		check(near(buf[0], 0.0f) && near(buf[8], 0.5f) && near(buf[24], -0.5f), "sine peaks at a quarter period");
		phase = 0;
		renderOsc(kOscTriangle, 0x1000, phase, harm, buf, 32);
		check(near(buf[0], 0.5f) && near(buf[16], -0.5f), "triangle spans ±0.5");
		phase = 0;
		renderOsc(99, 0x1000, phase, harm, buf, 8);
		check(buf[0] == 0.0f && buf[7] == 0.0f && !oscShapeKnown(99), "unknown shape is silent");
	}

	// Voice filters: initFilter's defaults leave the signal alone (the IIR delays it one sample).
	{
		const int16_t firId[8] = { 0x7FFF };
		const int16_t iirId[4] = { 0x7FFF };
		VoiceFilter f;
		float buf[8] = { 1, 0, 0, 0, 0, 0, 0, 0 };
		f.process(0, firId, iirId, buf, 8);
		check(buf[0] == 1.0f && buf[1] == 0.0f, "mode 0 bypasses both stages");
		f.reset();
		float imp[8] = { 1, 0, 0, 0, 0, 0, 0, 0 };
		f.process(0x20 | 8, firId, iirId, imp, 8);
		check(near(imp[0], 0.0f) && near(imp[1], 32767.0f / 32768.0f * 32767.0f / 32768.0f) && near(imp[2], 0.0f), "default taps: identity FIR, one-sample IIR");
		// One-pole low-pass through the IIR feedback term: out[n] = 0.5*in[n-1] + 0.5*out[n-1].
		f.reset();
		const int16_t lp[4] = { 0x4000, 0, 0x4000, 0 };
		float step[64];
		for (float& s : step) {
			s = 1.0f;
		}
		f.process(0x20, firId, lp, step, 64);
		check(step[0] == 0.0f && near(step[1], 0.5f) && near(step[2], 0.75f) && near(step[63], 1.0f, 1e-3f), "IIR feedback low-pass settles at DC gain 1");
		// FIR: a two-tap average.
		f.reset();
		const int16_t avg[8] = { 0x4000, 0x4000 };
		float x[4] = { 1, 1, 0, 0 };
		f.process(2, avg, iirId, x, 4);
		check(near(x[0], 0.5f) && near(x[1], 1.0f) && near(x[2], 0.5f) && near(x[3], 0.0f), "FIR two-tap average");
	}

	// FX lines: delay of whole subframes, FIR across subframe edges.
	{
		FxParams p;
		p.enabled     = true;
		p.delayBlocks = 2;
		p.taps[0]     = 0x4000;
		p.taps[1]     = 0x4000;
		FxLine line;
		float in[kSubframe] = {}, out[kSubframe];
		in[kSubframe - 1]   = 1.0f; // impulse at the last sample of subframe 0
		line.process(p, in, out);
		bool silent = true;
		for (float v : out) {
			silent = silent && v == 0.0f;
		}
		in[kSubframe - 1] = 0.0f;
		line.process(p, in, out);
		for (float v : out) {
			silent = silent && v == 0.0f;
		}
		check(silent, "nothing comes out before the delay");
		line.process(p, in, out);
		check(near(out[kSubframe - 1], 0.5f), "impulse comes out two subframes later, at the same sample");
		line.process(p, in, out);
		check(near(out[0], 0.5f), "the second tap reaches across the subframe edge");
		bool after = true;
		for (int n = 1; n < kSubframe; n++) {
			after = after && out[n] == 0.0f;
		}
		check(after, "and nothing else");
		line.process(p, in, out);
		check(near(out[kSubframe - 1], 0.25f), "the loop brings it back one delay later, filtered again (feedback)");
		// Changing the delay length clears the line.
		p.delayBlocks = 1;
		in[0]         = 1.0f;
		line.process(p, in, out);
		check(out[0] == 0.0f, "a new delay length starts empty");
		in[0] = 0.0f;
		line.process(p, in, out);
		check(near(out[0], 0.5f) && near(out[1], 0.5f), "one-subframe delay");
	}

	std::printf("%s (%d failures)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
	return g_failures == 0 ? 0 : 1;
}
