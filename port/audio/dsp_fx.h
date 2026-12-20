// Voice effects for the software DSP (port/audio/audio.cpp): oscillator voices, the per-voice
// FIR/IIR filters and the four FX lines (the delay/echo units the game configures per scene, used
// for cave and indoor reverb). Kept free of game headers so tests/audio_dsp_test.cpp can check it.
//
// Provenance. Nothing here comes from Dolphin. The parameter layouts and their defaults are read
// from the game's own code in this repo (src/JSystem/JAudio/JAS/JASDSPInterface.cpp:
// setOscInfo, initFilter, setFilterMode, setIIRFilterParam, setFIR8FilterParam, setFXLine and
// SEND_TABLE; JASChannel.cpp: the default mix configs). The oscillator shapes and the IIR form
// follow Dusklight (src/dusk/audio/DuskDsp.cpp, CC0). The FX line model (a feedback delay of
// whole subframes through an 8-tap FIR, with two sends) is inferred from the FxlineConfig values
// the game hands the DSP; see the FX line section below.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace p2dsp {

constexpr int kSubframe = 80; // samples per DSP subframe (2.5 ms at 32 kHz)

// ---------------------------------------------------------------------------------------------
// Oscillators. JASDsp::TChannel::setOscInfo puts the shape in mBytesPerBlock and clears
// mDataOffset. The phase is 16 bits and advances by pitch / 2 per sample, so pitch 0x1000
// (the resampler's 1.0) is a 1 kHz tone at 32 kHz.
// ---------------------------------------------------------------------------------------------
enum OscShape : uint16_t {
	kOscSquare50     = 0,
	kOscSaw          = 1,
	kOscSquare25     = 3,
	kOscTriangle     = 4,
	kOscSine         = 7,
	kOscSineVarStep  = 10,
	kOscEvolvingHarm = 11,
	kOscEvolvingRamp = 12,
};

// Table for kOscEvolvingHarm: rewritten once per audio frame (evolveHarmonicTable), so the
// timbre drifts over time.
struct HarmonicTable {
	int16_t v[64] = {};
	bool init     = false;
	void evolve()
	{
		if (!init) {
			v[62] = 8191;
			v[63] = 16383;
			init  = true;
		}
		uint32_t prev2 = (uint32_t)v[62];
		uint32_t prev1 = (uint32_t)v[63];
		for (int i = 0; i < 64; i += 2) {
			uint32_t cur = (uint32_t)v[i];
			v[i]         = (int16_t)((int32_t)(prev2 * prev1 - (cur << 16)) >> 16);
			prev2        = prev1;
			prev1        = cur;
			cur          = (uint32_t)v[i + 1];
			v[i + 1]     = (int16_t)((int32_t)(2u * (prev2 * prev1 + (cur << 16))) >> 16);
			prev2        = prev1;
			prev1        = cur;
		}
	}
};

inline bool oscShapeKnown(uint16_t shape)
{
	switch (shape) {
	case kOscSquare50:
	case kOscSaw:
	case kOscSquare25:
	case kOscTriangle:
	case kOscSine:
	case kOscSineVarStep:
	case kOscEvolvingHarm:
	case kOscEvolvingRamp:
		return true;
	default:
		return false;
	}
}

// Render `count` samples (about ±0.5 full scale) and advance `phase`. Unknown shapes are silent.
inline void renderOsc(uint16_t shape, uint16_t pitch, uint16_t& phase, const HarmonicTable& harm, float* out, int count)
{
	const uint16_t step = (uint16_t)(pitch >> 1);
	for (int n = 0; n < count; n++) {
		float s;
		switch (shape) {
		case kOscSquare50:
			s = phase < 0x8000u ? 0.5f : -0.5f;
			break;
		case kOscSquare25:
			s = phase < 0x4000u ? 0.5f : -0.5f;
			break;
		case kOscSaw:
		case kOscEvolvingRamp:
			s = (float)(int16_t)phase / 32768.0f;
			break;
		case kOscSine:
		case kOscSineVarStep:
			s = std::sin((float)phase * (6.28318531f / 65536.0f)) * 0.5f;
			break;
		case kOscTriangle:
			s = 0.5f - std::fabs((float)(int16_t)phase / 32768.0f);
			break;
		case kOscEvolvingHarm:
			s = harm.v[phase >> 10] / 32768.0f;
			break;
		default:
			s = 0.0f;
			break;
		}
		out[n] = s;
		phase  = (uint16_t)(phase + step);
	}
}

// ---------------------------------------------------------------------------------------------
// Per-voice filters. setFilterMode stores (mode & 0x20) | length: bit 0x20 turns on the IIR stage
// (four Q15 parameters), the low five bits turn on the FIR stage (eight Q15 taps; a length above
// eight uses all eight). initFilter's defaults ({0x7FFF, 0, ...} for both) leave the sound as is.
// IIR: out[n] = (p0*in[n-1] + p1*in[n-2] + p2*out[n-1] + p3*out[n-2]) / 32768.
// ---------------------------------------------------------------------------------------------
struct VoiceFilter {
	float fir[8] = {}; // input history, newest first
	float iin1 = 0, iin2 = 0, iout1 = 0, iout2 = 0;
	void reset() { *this = VoiceFilter{}; }

	void process(uint16_t mode, const int16_t* firTaps, const int16_t* iir, float* buf, int count)
	{
		const int firLen = std::min<int>(mode & 0x1F, 8);
		if (firLen > 0) {
			float c[8];
			for (int k = 0; k < 8; k++) {
				c[k] = k < firLen ? firTaps[k] / 32768.0f : 0.0f;
			}
			for (int n = 0; n < count; n++) {
				for (int k = 7; k > 0; k--) {
					fir[k] = fir[k - 1];
				}
				fir[0]  = buf[n];
				float y = 0.0f;
				for (int k = 0; k < firLen; k++) {
					y += c[k] * fir[k];
				}
				buf[n] = y;
			}
		}
		if (mode & 0x20) {
			const float b1 = iir[0] / 32768.0f, b2 = iir[1] / 32768.0f, a1 = iir[2] / 32768.0f, a2 = iir[3] / 32768.0f;
			for (int n = 0; n < count; n++) {
				const float y = std::clamp(b1 * iin1 + b2 * iin2 + a1 * iout1 + a2 * iout2, -1.0f, 1.0f);
				iin2          = iin1;
				iin1          = buf[n];
				iout2         = iout1;
				iout1         = y;
				buf[n]        = y;
			}
		}
	}
};

// ---------------------------------------------------------------------------------------------
// FX lines. JASDsp::setFXLine gives each of the four lines: an enable (mBufferStatus), a delay
// length in subframes (_02, the game allocates that many 80-sample blocks), eight Q15 FIR taps
// (_10) and two sends, each a bus address from SEND_TABLE (_08, _0C) with a Q15 volume (_0A, _0E).
//
// Model (inferred, see the provenance note at the top): a feedback delay, the classic comb
// reverb. The line's buffer holds input + FIR(delayed buffer), so each pass round the loop comes
// back filtered and quieter, and the sends carry FIR(delayed buffer). The game's own numbers fit
// this and not a single echo: its cave lines use 48 subframes (120 ms), low-pass taps whose sum is
// about 0.73 (a tail of a few seconds that loses treble on every repeat) and sends of only 0.125;
// as a one-shot echo that would be inaudible. The loop is clamped so odd taps cannot run away.
//
// Line i takes its input from bus kFxInputBus[i] (audio.cpp): the default mix configs send the
// FX mix of a voice's left and right to 0xDC0 and 0xE20 (bus connect 3 and 4), and connects 5 and
// 6 are the next two buses in the same table. A send to a bus that is itself an FX input feeds
// that line on the next subframe.
// ---------------------------------------------------------------------------------------------
struct FxParams {
	bool enabled        = false;
	int delayBlocks     = 0;
	int16_t taps[8]     = {};
	uint16_t sendBus[2] = {};
	int16_t sendVol[2]  = {};
};

struct FxLine {
	std::vector<float> ring; // delayBlocks * kSubframe samples
	int pos          = 0;
	float firHist[7] = {}; // last 7 delayed samples, newest first
	int delayBlocks  = -1;
	void reset()
	{
		std::fill(ring.begin(), ring.end(), 0.0f);
		std::fill(std::begin(firHist), std::end(firHist), 0.0f);
		pos = 0;
	}

	// Push one subframe of input; write the line's output (the filtered, delayed loop) to
	// out[kSubframe]. With no delay there is no loop: the input is filtered straight through.
	void process(const FxParams& p, const float* in, float* out)
	{
		if (p.delayBlocks != delayBlocks) {
			delayBlocks = p.delayBlocks;
			ring.assign((size_t)std::max(0, delayBlocks) * kSubframe, 0.0f);
			reset();
		}
		float delayed[kSubframe];
		if (ring.empty()) {
			std::copy_n(in, kSubframe, delayed);
		} else {
			std::copy_n(&ring[pos], kSubframe, delayed);
		}
		float c[8];
		for (int k = 0; k < 8; k++) {
			c[k] = p.taps[k] / 32768.0f;
		}
		for (int n = 0; n < kSubframe; n++) {
			float y = c[0] * delayed[n];
			for (int k = 1; k < 8; k++) {
				y += c[k] * (n - k >= 0 ? delayed[n - k] : firHist[k - 1 - n]);
			}
			out[n] = y;
		}
		for (int k = 0; k < 7; k++) {
			firHist[k] = delayed[kSubframe - 1 - k];
		}
		if (!ring.empty()) {
			for (int n = 0; n < kSubframe; n++) {
				ring[pos + n] = std::clamp(in[n] + out[n], -4.0f, 4.0f);
			}
			pos = (pos + kSubframe) % (int)ring.size();
		}
	}
};

} // namespace p2dsp
