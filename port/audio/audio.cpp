// Audio for host builds: the audio interface (AI DMA → SDL audio stream) and a software stand-in for
// the GameCube DSP running JAudio's voice microcode.
//
// Frame protocol (JASAiCtrl.cpp / JASAudioThread.cpp): the audio thread calls DsyncFrame2 with a
// left and a right output buffer for `subframes` × 80 samples, then expects one "subframe done"
// mail (0xF355FFxx) per subframe; between mails it updates the voice table (JASDsp::TChannel).
// Here the whole frame is rendered at once and the mails are delivered as interrupts. The AI DMA
// callback is raised from a host thread as the SDL stream drains, which paces everything.
//
// Voice model (after the JAudio/"Zelda" microcode as documented by Dolphin's HLE):
//   mIsActive        voice enabled                mIsFinished     set by the DSP when it ends
//   mIsPlaying       start request; the DSP clears it when it (re)initialises the voice
//   mPitch           resampling ratio, 0x1000 = one input sample per output sample
//   mMixer[0..5]     {bus, target volume, current volume, flags}; volumes ramp over a subframe
//   mDataOffset      ARAM address of the sample data; mSampleOffset is the current read address
//   mCurrentSampleOffset  samples left before the loop point / end (the stream code edits it)
//   mLoopOffset != 0 looping, from mLoopStartOffset (ADPCM history mLast/mPenult at that point)
//   mNextSampleOffset loop end / sample count       mForcedStop      stop request
//
// Effects (dsp_fx.h): oscillator voices (mDataOffset 0, shape in mBytesPerBlock), the per-voice
// FIR/IIR filters (mFilterMode) and the four FX lines (delay + FIR + two sends) that give caves
// their echo. Voices mix into all eleven buses of the game's bus table; the FX lines read the
// reverb-send buses and send back into the main left/right pair.
#include "JSystem/JAudio/JAS/JASDsp.h"
#include "dsp_fx.h"

#include <dolphin/ai.h>
#include <dolphin/ar.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" void p2_raise_interrupt(void (*fn)(void*), void* arg);

extern "C" int p2_audio_enabled(void)
{
	// Latched on first use: the sound system is either built at boot or not at all (audio.enabled
	// needs a restart). gP2Config is filled by the launcher before the game starts.
	static const int enabled = gP2Config.audioEnabled ? 1 : 0;
	return enabled;
}

// Settings the mixer and AI threads read: set by the launcher (p2_host.h), read lock-free here.
namespace {
std::atomic<float> g_masterGain{1.0f};
std::atomic<float> g_duckTarget{1.0f}; // mute in background / pause in menu; ramped in the mixer
// Pause While Menu Is Open: voices playing the game's system sound effects (the menu cues) take
// g_uiGainTarget instead of the duck, so the menu is not silent while the game is.
std::atomic<bool> g_menuHold{false};
std::atomic<float> g_uiGainTarget{1.0f};
std::atomic<bool> g_audioDebug{false};
std::atomic<bool> g_voiceLog{false};
// audio.reverb: reverb (the FX lines) and the voice filters. Off gives the dry mix of earlier builds.
std::atomic<bool> g_effects{true};
std::mutex g_dumpPathLock;
std::string g_dumpPath;
} // namespace

extern "C" void p2_audio_set_master_gain(float gain)
{
	g_masterGain.store(gain < 0.0f ? 0.0f : (gain > 1.0f ? 1.0f : gain), std::memory_order_relaxed);
}

extern "C" void p2_audio_set_duck(float gain)
{
	g_duckTarget.store(gain < 0.0f ? 0.0f : (gain > 1.0f ? 1.0f : gain), std::memory_order_relaxed);
}

extern "C" void p2_audio_set_menu_hold(int held, float uiGain)
{
	g_uiGainTarget.store(uiGain < 0.0f ? 0.0f : (uiGain > 1.0f ? 1.0f : uiGain), std::memory_order_relaxed);
	g_menuHold.store(held != 0, std::memory_order_relaxed);
}

extern "C" unsigned long long p2_game_ui_voice_mask(void); // port/game/ui_sound.cpp

extern "C" void p2_audio_set_debug(int debug, int voiceLog)
{
	g_audioDebug.store(debug != 0, std::memory_order_relaxed);
	g_voiceLog.store(voiceLog != 0, std::memory_order_relaxed);
}

extern "C" void p2_audio_set_effects(int enabled)
{
	g_effects.store(enabled != 0, std::memory_order_relaxed);
}

extern "C" int p2_audio_debug(void)
{
	return g_audioDebug.load(std::memory_order_relaxed) ? 1 : 0;
}

extern "C" void p2_audio_set_dump_path(const char* path)
{
	std::lock_guard lk(g_dumpPathLock);
	g_dumpPath = path != nullptr ? path : "";
}

// ============================================================================================
// AI
// ============================================================================================
namespace {

constexpr int kOutputRate = 32000;

std::mutex g_aiLock;
std::condition_variable g_aiCv;
uintptr_t g_dmaAddr      = 0;
u32 g_dmaLen             = 0;
u32 g_dmaGeneration      = 0;
bool g_dmaRunning        = false;
AIDCallback g_dmaCallback = nullptr;
u32 g_aiDspRate          = 0;
bool g_aiThreadStarted   = false;
std::atomic<bool> g_aiQuit{false}; // p2_audio_shutdown ran (stored under g_aiLock, read under either lock)
std::mutex g_streamLock;   // guards g_stream: opened by AIStartDMA, used by the AI thread, destroyed by p2_audio_shutdown
SDL_AudioStream* g_stream = nullptr;

std::atomic<int> g_dmaIrqs{0}, g_dspFrames{0}, g_mailIrqs{0};
int g_mailsQueuedDbg();
int g_mailsPendingDbg();
void dmaInterrupt(void*)
{
	g_dmaIrqs++;
	if (g_dmaCallback) {
		g_dmaCallback();
	}
}

// tools.audioDumpPath (MPPM_AUDIO_DUMP=<file.wav>): also write the output to a WAV file (for
// checking audio headless).
FILE* openDump()
{
	std::string path;
	{
		std::lock_guard lk(g_dumpPathLock);
		path = g_dumpPath;
	}
	if (path.empty()) {
		return nullptr;
	}
	FILE* f = std::fopen(path.c_str(), "wb");
	if (f != nullptr) {
		std::fwrite("RIFF\xff\xff\xff\x7fWAVEfmt \x10\0\0\0\x01\0\x02\0", 1, 24, f);
		const u32 rate = kOutputRate, bytes = kOutputRate * 4;
		std::fwrite(&rate, 4, 1, f);
		std::fwrite(&bytes, 4, 1, f);
		std::fwrite("\x04\0\x10\0data\xff\xff\xff\x7f", 1, 12, f);
	}
	return f;
}

void aiThreadMain()
{
	std::vector<s16> swapped;
	FILE* dump        = openDump();
	const auto finish = [&dump] {
		if (dump != nullptr) {
			std::fclose(dump);
			dump = nullptr;
		}
	};
	for (;;) {
		std::unique_lock lk(g_aiLock);
		g_aiCv.wait_for(lk, std::chrono::milliseconds(2), [] { return g_aiQuit || (g_dmaRunning && g_dmaAddr != 0); });
		if (g_aiQuit) {
			finish(); // shutting down: close the WAV dump and end the thread
			return;
		}
		if (!g_dmaRunning || g_dmaAddr == 0) {
			continue;
		}
		const uintptr_t addr = g_dmaAddr;
		const u32 len        = g_dmaLen;
		const u32 gen        = g_dmaGeneration;
		lk.unlock();

		std::unique_lock streamLk(g_streamLock);
		if (g_aiQuit) {
			finish();
			return;
		}
		if (g_stream == nullptr) {
			// No audio device: nothing to feed. Wait for the next buffer or a stop instead of spinning.
			streamLk.unlock();
			lk.lock();
			g_aiCv.wait_for(lk, std::chrono::milliseconds(30), [gen] { return g_aiQuit || g_dmaGeneration != gen || !g_dmaRunning; });
			continue;
		}
		// Keep about two DMA buffers queued.
		if (SDL_GetAudioStreamQueued(g_stream) > (int)len * 2) {
			streamLk.unlock();
			SDL_DelayNS(1000000);
			continue;
		}

		// The DMA buffer holds host-order s16 pairs in right/left order; SDL wants left/right.
		const u32 count = len / 2;
		swapped.resize(count);
		const s16* src = reinterpret_cast<const s16*>(addr);
		for (u32 i = 0; i + 1 < count; i += 2) {
			swapped[i]     = src[i + 1];
			swapped[i + 1] = src[i];
		}
		SDL_PutAudioStreamData(g_stream, swapped.data(), (int)(count * sizeof(s16)));
		if (dump != nullptr) {
			std::fwrite(swapped.data(), sizeof(s16), count, dump);
			std::fflush(dump);
		}

		// Like the hardware: the callback fires when the buffer starts playing, and the game
		// answers by arming the next one (AIInitDMA). Only raise it again once the game has
		// answered, so a starved audio thread does not get its small message queue flooded
		// (that drops its DSP messages and stalls the mixer); meanwhile the last buffer repeats.
		static u32 s_raisedGen = ~0u;
		static auto s_raisedAt = std::chrono::steady_clock::now();
		const auto now         = std::chrono::steady_clock::now();
		if (gen != s_raisedGen || now - s_raisedAt > std::chrono::milliseconds(50)) {
			s_raisedGen = gen;
			s_raisedAt  = now;
			p2_raise_interrupt(dmaInterrupt, nullptr);
		}
		{
			static auto s_last = std::chrono::steady_clock::now();
			if (p2_audio_debug() && std::chrono::steady_clock::now() - s_last > std::chrono::seconds(1)) {
				s_last = std::chrono::steady_clock::now();
				std::fprintf(stderr, "mppm audio: dma irqs %d, dsp frames %d, mails %d (queued %d pending %d), queued %d\n", g_dmaIrqs.load(), g_dspFrames.load(), g_mailIrqs.load(), g_mailsQueuedDbg(), g_mailsPendingDbg(), SDL_GetAudioStreamQueued(g_stream));
			}
		}
		streamLk.unlock();
		lk.lock();
		g_aiCv.wait_for(lk, std::chrono::milliseconds(30), [gen] { return g_aiQuit || g_dmaGeneration != gen || !g_dmaRunning; });
	}
}

} // namespace

extern "C" {

// Quitting: stop feeding the audio device and close it before Aurora shuts SDL down.
void p2_audio_shutdown(void)
{
	{
		std::lock_guard lk(g_aiLock);
		g_dmaRunning = false;
		g_aiQuit     = true;
	}
	g_aiCv.notify_all(); // the AI thread sees g_aiQuit, closes its WAV dump and ends
	std::lock_guard streamLk(g_streamLock);
	if (g_stream != nullptr) {
		SDL_DestroyAudioStream(g_stream);
		g_stream = nullptr;
	}
}

void AIInit(u8*) { }

void AIInitDMA(uintptr_t addr, u32 length)
{
	std::lock_guard lk(g_aiLock);
	g_dmaAddr = addr;
	g_dmaLen  = length;
	g_dmaGeneration++;
	g_aiCv.notify_all();
}

void AIStartDMA(void)
{
	if (!p2_audio_enabled()) {
		return; // without audio the JAudio thread just waits, as before
	}
	{
		std::lock_guard streamLk(g_streamLock);
		if (g_aiQuit) {
			return; // shutting down: don't reopen the device p2_audio_shutdown just closed
		}
		if (g_stream == nullptr) {
			SDL_InitSubSystem(SDL_INIT_AUDIO);
		SDL_AudioSpec spec{};
			spec.format   = SDL_AUDIO_S16;
			spec.channels = 2;
			spec.freq     = kOutputRate;
			g_stream      = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
			if (g_stream != nullptr) {
				SDL_ResumeAudioStreamDevice(g_stream);
			} else {
				SDL_Log("mppm: could not open an audio device: %s", SDL_GetError());
			}
		}
	}
	std::lock_guard lk(g_aiLock);
	if (g_aiQuit) {
		return;
	}
	g_dmaRunning = true;
	if (!g_aiThreadStarted) {
		g_aiThreadStarted = true;
		std::thread(aiThreadMain).detach();
	}
	g_aiCv.notify_all();
}

void AIStopDMA(void)
{
	std::lock_guard lk(g_aiLock);
	g_dmaRunning = false;
	g_aiCv.notify_all();
}

AIDCallback AIRegisterDMACallback(AIDCallback cb)
{
	AIDCallback old = g_dmaCallback;
	g_dmaCallback   = cb;
	return old;
}

u32 AIGetDSPSampleRate(void) { return g_aiDspRate; }
void AISetDSPSampleRate(u32 rate) { g_aiDspRate = rate; }

} // extern "C"

// ============================================================================================
// DSP
// ============================================================================================
namespace {

constexpr int kSubframeSamples = 80;
constexpr int kMaxVoices       = 64;
constexpr int kMixers          = 6;

// AFC ADPCM predictor coefficients (JASDSPInterface.cpp DSPADPCM_FILTER), 1.0 = 0x800.
const s16 kAfcCoef[16][2] = {
	{ 0, 0 },          { 0x800, 0 },      { 0, 0x800 },      { 0x400, 0x400 },  { 0x1000, -0x800 }, { 0xE00, -0x600 },
	{ 0xC00, -0x400 }, { 0x1200, -0xA00 }, { 0x1068, -0x8C8 }, { 0x12C0, -0x8FC }, { 0x1400, -0xC00 }, { 0x800, -0x800 },
	{ 0x400, -0x400 }, { -0x400, 0x400 },  { -0x400, 0 },      { -0x800, 0 },
};

struct VoiceState {
	bool initialised = false;
	s16 block[16];       // decoded samples of the current block
	int blockPos   = 16; // next sample index in `block`
	int blockLen   = 0;
	s16 hist1      = 0;
	s16 hist2      = 0;
	s16 cur        = 0; // interpolation pair
	s16 next       = 0;
	u32 frac       = 0; // 16.16 position between cur and next
	u16 oscPhase   = 0;
	p2dsp::VoiceFilter filter;
};

// The game's bus table (JASDSPInterface.cpp connect_table / SEND_TABLE, without the null entry).
constexpr int kBusCount           = 11;
constexpr u16 kBusAddr[kBusCount] = { 0xD00, 0xD60, 0xDC0, 0xE20, 0xE80, 0xEE0, 0xCA0, 0xF40, 0xFA0, 0xB00, 0x9A0 };
constexpr int kBusMainL = 0, kBusMainR = 1;
constexpr int kFxLines              = 4;
constexpr int kFxInputBus[kFxLines] = { 2, 3, 4, 5 }; // 0xDC0, 0xE20, 0xE80, 0xEE0 (see dsp_fx.h)

int busIndex(u16 addr)
{
	for (int i = 0; i < kBusCount; i++) {
		if (kBusAddr[i] == addr) {
			return i;
		}
	}
	return -1;
}

// One subframe of every bus.
struct Buses {
	f32 b[kBusCount][kSubframeSamples];
	void clear() { std::memset(b, 0, sizeof(b)); }
};

JASDsp::TChannel* g_voices = nullptr;
JASDsp::Fxline* g_fxLines  = nullptr;
p2dsp::FxLine g_fxState[kFxLines];
p2dsp::HarmonicTable g_harmonic;
double g_busEnergy[kBusCount] = {}; // debug: energy per bus since the last log (before the FX lines)
int g_voiceCount           = 0;
DSPCallback g_dspCallback  = nullptr;
VoiceState g_state[kMaxVoices];
f32 g_mixerLevel = 1.0f;

std::atomic<int> g_mailsPending{0};

const u8* aram() { return reinterpret_cast<const u8*>(ARGetStorageAddress()); }

s16 clamp16(s32 v) { return (s16)std::clamp(v, -32768, 32767); }

// Output saturation with a soft knee above about -2.7 dBFS instead of hard clipping.
s16 softClip(f32 v)
{
	constexpr f32 kKnee = 24000.0f, kRoom = 32767.0f - kKnee;
	const f32 mag       = std::fabs(v);
	if (mag > kKnee) {
		v = std::copysign(kKnee + kRoom * std::tanh((mag - kKnee) / kRoom), v);
	}
	return clamp16((s32)std::lrint(v));
}


JASDsp::TChannel::TMixer* mixerAt(JASDsp::TChannel* ch, int i)
{
	// six mixers from offset 0x10 (the struct names four; the next two live in _30)
	return reinterpret_cast<JASDsp::TChannel::TMixer*>(reinterpret_cast<u8*>(ch) + 0x10) + i;
}

// Decode the next block of the voice at its current ARAM address into st.block.
void decodeBlock(JASDsp::TChannel* ch, VoiceState& st)
{
	// A bad offset from the game must not read past ARAM: play silence for that block instead.
	const bool afc = ch->mSamplesPerBlock == 16 && (ch->mBytesPerBlock == 9 || ch->mBytesPerBlock == 5);
	const u32 need = afc ? ch->mBytesPerBlock : (ch->mBytesPerBlock == 16 ? 2 : 1); // bytes read below
	const u32 size = ARGetSize();
	if (aram() == nullptr || ch->mSampleOffset > size || size - ch->mSampleOffset < need) {
		st.blockLen = afc ? 16 : 1;
		std::fill_n(st.block, st.blockLen, (s16)0);
		ch->mSampleOffset += need;
		st.blockPos = 0;
		return;
	}
	const u8* base = aram() + ch->mSampleOffset;
	if (ch->mSamplesPerBlock == 16 && ch->mBytesPerBlock == 9) {
		const int header = base[0];
		const int shift  = header >> 4;
		const int idx    = header & 0xF;
		for (int i = 0; i < 16; i++) {
			int nibble = (i & 1) ? (base[1 + i / 2] & 0xF) : (base[1 + i / 2] >> 4);
			if (nibble >= 8) {
				nibble -= 16;
			}
			// Shift as unsigned: a negative nibble shifted left is undefined behaviour.
			s32 sample = (s32)(((u32)nibble << shift) << 11) + kAfcCoef[idx][0] * st.hist1 + kAfcCoef[idx][1] * st.hist2;
			const s16 out = clamp16(sample >> 11);
			st.hist2      = st.hist1;
			st.hist1      = out;
			st.block[i]   = out;
		}
		st.blockLen = 16;
		ch->mSampleOffset += 9;
	} else if (ch->mSamplesPerBlock == 16 && ch->mBytesPerBlock == 5) {
		const int header = base[0];
		const int shift  = header >> 4;
		const int idx    = header & 0xF;
		for (int i = 0; i < 16; i++) {
			int crumb = (base[1 + i / 4] >> (6 - 2 * (i & 3))) & 3;
			if (crumb >= 2) {
				crumb -= 4;
			}
			s32 sample = (s32)(((u32)crumb << shift) << 13) + kAfcCoef[idx][0] * st.hist1 + kAfcCoef[idx][1] * st.hist2;
			const s16 out = clamp16(sample >> 11);
			st.hist2      = st.hist1;
			st.hist1      = out;
			st.block[i]   = out;
		}
		st.blockLen = 16;
		ch->mSampleOffset += 5;
	} else if (ch->mBytesPerBlock == 16) { // PCM16, big-endian in ARAM
		st.block[0] = (s16)((base[0] << 8) | base[1]);
		st.blockLen = 1;
		ch->mSampleOffset += 2;
	} else { // PCM8
		st.block[0] = (s16)((s8)base[0] * 256); // not << 8: negative left shifts are undefined
		st.blockLen = 1;
		ch->mSampleOffset += 1;
	}
	st.blockPos = 0;
}

u32 blockBytes(const JASDsp::TChannel* ch)
{
	if (ch->mSamplesPerBlock == 16) {
		return ch->mBytesPerBlock;
	}
	return ch->mBytesPerBlock == 16 ? 2 : 1;
}

// Seek to sample `pos` (relative to mDataOffset) and prime the block decoder there.
void seekVoice(JASDsp::TChannel* ch, VoiceState& st, u32 pos)
{
	const u32 spb     = ch->mSamplesPerBlock ? ch->mSamplesPerBlock : 1;
	ch->mSampleOffset = ch->mDataOffset + (pos / spb) * blockBytes(ch);
	decodeBlock(ch, st);
	st.blockPos = pos % spb;
}

// Next input sample; false when a non-looping voice has run out.
bool fetchSample(JASDsp::TChannel* ch, VoiceState& st, s16& out)
{
	if ((s32)ch->mCurrentSampleOffset <= 0) {
		if (ch->mLoopOffset == 0) {
			return false;
		}
		st.hist1 = ch->mLast;
		st.hist2 = ch->mPenult;
		seekVoice(ch, st, ch->mLoopStartOffset);
		ch->mCurrentSampleOffset = ch->mNextSampleOffset - ch->mLoopStartOffset;
		if ((s32)ch->mCurrentSampleOffset <= 0) {
			return false;
		}
	}
	if (st.blockPos >= st.blockLen) {
		decodeBlock(ch, st);
	}
	out = st.block[st.blockPos++];
	ch->mCurrentSampleOffset--;
	return true;
}

// setOscInfo: no wave data (mDataOffset 0), 16 "samples per block", the shape in mBytesPerBlock.
bool isOscVoice(const JASDsp::TChannel* ch)
{
	return ch->mDataOffset == 0 && ch->mSamplesPerBlock == 16 && p2dsp::oscShapeKnown(ch->mBytesPerBlock);
}

std::atomic<int> g_voiceStarts{0};
bool vlog() { return g_voiceLog.load(std::memory_order_relaxed); }
void startVoice(JASDsp::TChannel* ch, VoiceState& st)
{
	g_voiceStarts++;
	if (vlog()) {
		std::fprintf(stderr, "VSTART %p spb=%d bpb=%d pitch=%04x data=%x blk=%x len=%x loop=%d ls=%x auto=%d lvl=%x m0=%x/%x m1=%x/%x\n", (void*)ch,
		             ch->mSamplesPerBlock, ch->mBytesPerBlock, (u16)ch->mPitch, ch->mDataOffset, ch->mBlockCount, ch->mNextSampleOffset,
		             ch->mLoopOffset, ch->mLoopStartOffset, ch->mIsMixerInitialized, ch->mMixerLevel, mixerAt(ch, 0)->mBusConnect,
		             (u16)mixerAt(ch, 0)->mMixVolume, mixerAt(ch, 1)->mBusConnect, (u16)mixerAt(ch, 1)->mMixVolume);
	}
	st              = VoiceState{};
	st.initialised  = true;
	if (isOscVoice(ch)) {
		ch->mIsPlaying = 0;
		return;
	}
	const u32 start = (ch->mSamplesPerBlock == 1) ? ch->mBlockCount : 0; // PCM may start mid-wave
	ch->mCurrentSampleOffset = ch->mNextSampleOffset > start ? ch->mNextSampleOffset - start : 0;
	if (ch->mBytesPerBlock >= 4) {
		seekVoice(ch, st, start);
	}
	s16 s = 0;
	fetchSample(ch, st, s);
	st.cur = s;
	fetchSample(ch, st, s);
	st.next = s;
	ch->mIsPlaying = 0;
}

// Mix one subframe of voice `index` into `bus` (every bus of the game's table; see Buses).
void renderVoice(int index, Buses& bus)
{
	constexpr int count  = kSubframeSamples;
	JASDsp::TChannel* ch = &g_voices[index];
	VoiceState& st       = g_state[index];
	if (!ch->mIsActive || ch->mIsFinished) {
		if (vlog() && st.initialised) std::fprintf(stderr, "VSTOP %p inactive act=%d fin=%d left=%d\n", (void*)ch, ch->mIsActive, ch->mIsFinished, (s32)ch->mCurrentSampleOffset);
		st.initialised = false;
		return;
	}
	if (ch->mForcedStop) {
		if (vlog() && st.initialised) std::fprintf(stderr, "VSTOP %p forced left=%d\n", (void*)ch, (s32)ch->mCurrentSampleOffset);
		ch->mIsFinished = 1;
		st.initialised  = false;
		return;
	}
	const bool osc = isOscVoice(ch);
	if (ch->mIsPlaying || !st.initialised) {
		if (!osc && ch->mBytesPerBlock < 4) {
			ch->mIsPlaying = 0; // a wave format this DSP does not decode (JASWaveInfo formats 4-7)
			st.initialised = true;
			return;
		}
		startVoice(ch, st);
	}
	if (ch->mPauseFlag || (!osc && ch->mBytesPerBlock < 4)) {
		return;
	}

	f32 voice[kSubframeSamples];
	bool ended = false;
	if (osc) {
		p2dsp::renderOsc(ch->mBytesPerBlock, (u16)ch->mPitch, st.oscPhase, g_harmonic, voice, count);
	} else {
		// Resample this subframe into a scratch buffer.
		const u32 step = (u32)(u16)ch->mPitch << 4; // 0x1000 → 0x10000
		for (int n = 0; n < count; n++) {
			voice[n] = (st.cur + (st.next - st.cur) * (f32)(st.frac & 0xFFFF) / 65536.0f) / 32768.0f;
			st.frac += step;
			while (st.frac >= 0x10000) {
				st.frac -= 0x10000;
				st.cur = st.next;
				s16 s  = 0;
				if (!ended && !fetchSample(ch, st, s)) {
					ended = true;
				}
				st.next = ended ? 0 : s;
			}
		}
	}

	if (g_effects.load(std::memory_order_relaxed)) {
		st.filter.process(ch->mFilterMode, ch->mFir8FilterParam, ch->mIirFilterParam, voice, count);
	}

	// Auto mixer (mix config 0xFFFF, set up through initAutoMixer/setAutoMixer): level in
	// mMixerLevel, pan in the high byte of mVolumeAndPan (0..127), FX mix in the high byte of
	// mFxMixAndDolby (0..127). The six bus mixers are left uninitialised by the game in this mode.
	// The FX mix feeds the reverb sends the way the default mix configs do (dry level × FX mix).
	if (ch->mIsMixerInitialized) {
		const f32 from = ch->mCurrentMixerValue / 32768.0f;
		const f32 to   = ch->mMixerLevel / 32768.0f;
		ch->mCurrentMixerValue = ch->mMixerLevel;
		const f32 pan  = std::clamp((ch->mVolumeAndPan >> 8) / 127.0f, 0.0f, 1.0f);
		const f32 gl   = std::cos(pan * 1.5707963f);
		const f32 gr   = std::sin(pan * 1.5707963f);
		const f32 fx   = std::clamp((ch->mFxMixAndDolby >> 8) / 127.0f, 0.0f, 1.0f);
		for (int n = 0; n < count; n++) {
			const f32 v = voice[n] * (from + (to - from) * n / count);
			bus.b[kBusMainL][n] += v * gl;
			bus.b[kBusMainR][n] += v * gr;
			bus.b[kFxInputBus[0]][n] += v * gl * fx;
			bus.b[kFxInputBus[1]][n] += v * gr * fx;
		}
	} else {
		// Bus mixers, Q15 volumes ramping from the current to the target value over the subframe.
		for (int m = 0; m < kMixers; m++) {
			JASDsp::TChannel::TMixer* mixer = mixerAt(ch, m);
			const int b    = busIndex(mixer->mBusConnect);
			const f32 from = (s16)mixer->mBaseVolume / 32768.0f;
			const f32 to   = mixer->mMixVolume / 32768.0f;
			mixer->mBaseVolume = mixer->mMixVolume;
			if (b < 0 || (from == 0.0f && to == 0.0f)) {
				continue;
			}
			for (int n = 0; n < count; n++) {
				bus.b[b][n] += voice[n] * (from + (to - from) * n / count);
			}
		}
	}

	if (ended) {
		if (vlog()) std::fprintf(stderr, "VSTOP %p ended\n", (void*)ch);
		ch->mIsFinished = 1;
		st.initialised  = false;
	}
}

// Read the game's FX line table (DsetupTable's last argument, filled by JASDsp::setFXLine).
p2dsp::FxParams fxParams(int line)
{
	p2dsp::FxParams p;
	if (g_fxLines == nullptr) {
		return p;
	}
	const JASDsp::Fxline& fx = g_fxLines[line];
	p.enabled                = fx.mBufferStatus != 0 && fx.mAudioBuffer != nullptr;
	p.delayBlocks            = std::min<int>(fx._02, 64); // the game's largest scene buffer is far below this
	for (int k = 0; k < 8; k++) {
		p.taps[k] = (s16)fx._10[k];
	}
	p.sendBus[0] = fx._08;
	p.sendVol[0] = (s16)fx._0A;
	p.sendBus[1] = fx._0C;
	p.sendVol[1] = (s16)fx._0E;
	return p;
}

// Run the FX lines on one subframe: each reads its input bus and adds its two sends. A send into
// another FX input (feedback, or one line feeding the next) lands in `carry`, which seeds the
// buses of the next subframe.
void runFxLines(Buses& bus, Buses& carry)
{
	carry.clear();
	for (int i = 0; i < kFxLines; i++) {
		const p2dsp::FxParams p = fxParams(i);
		if (!p.enabled) {
			if (g_fxState[i].delayBlocks >= 0) {
				g_fxState[i] = p2dsp::FxLine{}; // off: drop the tail so a re-enable starts clean
			}
			continue;
		}
		f32 out[kSubframeSamples];
		g_fxState[i].process(p, bus.b[kFxInputBus[i]], out);
		for (int s = 0; s < 2; s++) {
			const int b = busIndex(p.sendBus[s]);
			if (b < 0 || p.sendVol[s] == 0) {
				continue;
			}
			const f32 vol = p.sendVol[s] / 32768.0f;
			const bool fb = std::find(std::begin(kFxInputBus), std::end(kFxInputBus), b) != std::end(kFxInputBus);
			f32* dst      = fb ? carry.b[b] : bus.b[b];
			for (int n = 0; n < kSubframeSamples; n++) {
				dst[n] += out[n] * vol;
			}
		}
	}
}

void logFxLines()
{
	std::fprintf(stderr, "mppm audio: bus energy");
	for (int b = 0; b < kBusCount; b++) {
		std::fprintf(stderr, " %x=%.3g", kBusAddr[b], g_busEnergy[b]);
		g_busEnergy[b] = 0.0;
	}
	std::fprintf(stderr, "\n");
	for (int i = 0; i < kFxLines; i++) {
		const p2dsp::FxParams p = fxParams(i);
		std::fprintf(stderr, "mppm audio: fx%d on=%d delay=%d taps=%d,%d,%d,%d,%d,%d,%d,%d send=%x/%d %x/%d\n", i, p.enabled, p.delayBlocks, p.taps[0], p.taps[1], p.taps[2],
		             p.taps[3], p.taps[4], p.taps[5], p.taps[6], p.taps[7], p.sendBus[0], p.sendVol[0], p.sendBus[1], p.sendVol[1]);
	}
}

std::mutex g_mailLock;
std::condition_variable g_mailCv;
int g_mailsQueued         = 0;
bool g_frameRequested     = false;
std::chrono::steady_clock::time_point g_lastFrameRequest;
bool g_mailThreadStarted  = false;

void mailInterrupt(void*);
int g_mailsQueuedDbg() { return g_mailsQueued; }
int g_mailsPendingDbg() { return g_mailsPending.load(); }

// Deliver queued mails: the next one as soon as the previous was read (DSPReadMailFromDSP wakes
// this thread), so the audio thread's small message queue never holds more than one frame's mails.
// No sleeps between mails: a frame's seven mails must all go out well within its 17.5 ms, and a
// short sleep can last a whole OS timer tick (15.6 ms on Windows by default), which ran the output
// dry and made the AI thread repeat its last buffer.
void mailThreadMain()
{
	for (;;) {
		std::unique_lock lk(g_mailLock);
		g_mailCv.wait_for(lk, std::chrono::milliseconds(5), [] { return g_mailsQueued > 0 && g_mailsPending.load() == 0; });
		// Watchdog: if a "subframe done" message got lost the audio thread waits for it forever
		// (it never asks for the next frame). Hand out one more mail after a long silence.
		if (g_mailsQueued == 0 && g_mailsPending.load() == 0 && g_frameRequested
		    && std::chrono::steady_clock::now() - g_lastFrameRequest > std::chrono::milliseconds(150)) {
			g_lastFrameRequest = std::chrono::steady_clock::now();
			g_mailsQueued++;
		}
		if (g_mailsQueued == 0 || g_mailsPending.load() > 0) {
			continue;
		}
		g_mailsQueued--;
		g_mailsPending.fetch_add(1);
		lk.unlock();
		p2_raise_interrupt(mailInterrupt, nullptr);
	}
}

void mailInterrupt(void*)
{
	g_mailIrqs++;
	if (g_dspCallback) {
		g_dspCallback(nullptr);
	}
}

} // namespace

// JAudio declares these with C++ linkage (JSystem/JAudio/DSP.h).
void DspBoot(DSPCallback callback) { g_dspCallback = callback; }
void DspFinishWork(u16) { }
void DSPReleaseHalt2(u32) { }
void DsetMixerLevel(f32 level) { g_mixerLevel = level; }

void DsetupTable(u32 count, uptr voices, uptr, uptr, uptr fxLines)
{
	g_fxLines    = reinterpret_cast<JASDsp::Fxline*>(fxLines);
	g_voices     = reinterpret_cast<JASDsp::TChannel*>(voices);
	g_voiceCount = std::min<int>(count, kMaxVoices);
}

void DsyncFrame2(u32 subframes, uptr left, uptr right)
{
	g_dspFrames++;
	s16* outL       = reinterpret_cast<s16*>(left);
	s16* outR       = reinterpret_cast<s16*>(right);
	const int total = (int)subframes * kSubframeSamples;
	// Mix buffers reused across frames (only the JAudio thread calls this).
	static std::vector<f32> fl, fr, ul, ur;
	const auto zeroed = [total](std::vector<f32>& b) {
		if ((int)b.size() < total) {
			b.resize(total);
		}
		std::fill_n(b.begin(), total, 0.0f);
	};
	zeroed(fl);
	zeroed(fr);
	// Menu cue voices (see g_menuHold) mix into their own pair, which the duck does not touch. A
	// voice stays a cue voice until it ends, release tail included. Their reverb sends are dropped.
	static bool s_uiVoice[kMaxVoices] = {};
	const bool held = g_menuHold.load(std::memory_order_relaxed);
	bool anyUi      = false;
	if (held && g_voices != nullptr) {
		const unsigned long long mask = p2_game_ui_voice_mask();
		for (int v = 0; v < g_voiceCount; v++) {
			if (!g_voices[v].mIsActive || g_voices[v].mIsFinished) {
				s_uiVoice[v] = false;
			} else if (v < 64 && (mask >> v) & 1) {
				s_uiVoice[v] = true;
			}
			anyUi = anyUi || s_uiVoice[v];
		}
	} else {
		std::fill(std::begin(s_uiVoice), std::end(s_uiVoice), false);
	}
	if (anyUi) {
		zeroed(ul);
		zeroed(ur);
	}
	const bool effects = g_effects.load(std::memory_order_relaxed);
	g_harmonic.evolve();
	if (g_voices != nullptr) {
		static Buses s_bus, s_ui, s_carry; // s_carry: FX feedback into the next subframe
		for (int sf = 0; sf < (int)subframes; sf++) {
			const int at = sf * kSubframeSamples;
			s_bus        = s_carry;
			if (anyUi) {
				s_ui.clear();
			}
			for (int v = 0; v < g_voiceCount; v++) {
				renderVoice(v, anyUi && s_uiVoice[v] ? s_ui : s_bus);
			}
			if (p2_audio_debug()) {
				for (int b = 0; b < kBusCount; b++) {
					for (int n = 0; n < kSubframeSamples; n++) {
						g_busEnergy[b] += (double)s_bus.b[b][n] * s_bus.b[b][n];
					}
				}
			}
			if (effects) {
				runFxLines(s_bus, s_carry);
			} else {
				s_carry.clear();
			}
			// Only the main pair reaches the output. The rest of the table (reverb sends, the
			// Dolby surround buses) is either consumed by the FX lines above or dropped.
			std::copy_n(s_bus.b[kBusMainL], kSubframeSamples, &fl[at]);
			std::copy_n(s_bus.b[kBusMainR], kSubframeSamples, &fr[at]);
			if (anyUi) {
				std::copy_n(s_ui.b[kBusMainL], kSubframeSamples, &ul[at]);
				std::copy_n(s_ui.b[kBusMainR], kSubframeSamples, &ur[at]);
			}
		}
	}
	static int s_frames = 0;
	if (p2_audio_debug() && g_voices != nullptr && (s_frames++ % 60) == 0) {
		int active = 0;
		for (int v = 0; v < g_voiceCount; v++) {
			JASDsp::TChannel* ch = &g_voices[v];
			if (ch->mIsActive) {
				active++;
				if (active <= 4) {
					std::fprintf(stderr, "mppm audio: v%d fin=%d play=%d pitch=%04x spb=%d bpb=%d data=%x cur=%x left=%d loop=%d mix0=%x/%x/%x mix1=%x/%x/%x auto=%x/%x\n", v,
					             ch->mIsFinished, ch->mIsPlaying, (u16)ch->mPitch, ch->mSamplesPerBlock, ch->mBytesPerBlock, ch->mDataOffset,
					             ch->mSampleOffset, (s32)ch->mCurrentSampleOffset, ch->mLoopOffset, mixerAt(ch, 0)->mBusConnect,
					             (u16)mixerAt(ch, 0)->mMixVolume, mixerAt(ch, 0)->mBaseVolume, mixerAt(ch, 1)->mBusConnect,
					             (u16)mixerAt(ch, 1)->mMixVolume, mixerAt(ch, 1)->mBaseVolume, ch->mMixerLevel, ch->mVolumeAndPan);
				}
			}
		}
		std::fprintf(stderr, "mppm audio: %d active voices, %d started so far, mixer level %f\n", active, g_voiceStarts.load(), g_mixerLevel);
		logFxLines();
	}
	const f32 gain = 32767.0f * (g_mixerLevel > 0.0f ? g_mixerLevel : 1.0f) * g_masterGain.load(std::memory_order_relaxed);
	// The duck gain glides to its target (about 0.1 s for a full swing) so muting never clicks.
	static f32 s_duck        = 1.0f;
	const f32 duckTarget     = g_duckTarget.load(std::memory_order_relaxed);
	constexpr f32 kDuckStep  = 1.0f / 3200.0f;
	static f32 s_uiGain      = 1.0f;
	const f32 uiGainTarget   = g_uiGainTarget.load(std::memory_order_relaxed);
	for (int n = 0; n < total; n++) {
		if (s_duck != duckTarget) {
			s_duck = s_duck < duckTarget ? std::min(duckTarget, s_duck + kDuckStep) : std::max(duckTarget, s_duck - kDuckStep);
		}
		if (s_uiGain != uiGainTarget) {
			s_uiGain = s_uiGain < uiGainTarget ? std::min(uiGainTarget, s_uiGain + kDuckStep)
			                                   : std::max(uiGainTarget, s_uiGain - kDuckStep);
		}
		fl[n] *= s_duck;
		fr[n] *= s_duck;
		if (anyUi) {
			fl[n] += ul[n] * s_uiGain;
			fr[n] += ur[n] * s_uiGain;
		}
		outL[n] = softClip(fl[n] * gain);
		outR[n] = softClip(fr[n] * gain);
	}
	// One "subframe done" mail per subframe, handed out one at a time by the mail thread (the
	// audio thread's message queue is small; mails sent all at once would be dropped).
	{
		std::lock_guard lk(g_mailLock);
		g_mailsQueued += (int)subframes;
		g_frameRequested   = true;
		g_lastFrameRequest = std::chrono::steady_clock::now();
		if (!g_mailThreadStarted) {
			g_mailThreadStarted = true;
			std::thread(mailThreadMain).detach();
		}
	}
	g_mailCv.notify_all();
}

extern "C" {

u32 DSPCheckMailFromDSP(void) { return g_mailsPending.load() > 0 ? 1 : 0; }

u32 DSPReadMailFromDSP(void)
{
	{
		std::lock_guard lk(g_mailLock);
		if (g_mailsPending.load() > 0) {
			g_mailsPending.fetch_sub(1);
		}
	}
	g_mailCv.notify_all(); // the mail thread hands out the next one
	return 0xF355FF00;
}

} // extern "C"
