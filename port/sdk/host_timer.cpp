// Host timer resolution. The retrace timer (os_thread.cpp), the audio threads (port/audio/audio.cpp)
// and the network code sleep with std::this_thread::sleep_for and timed condition variable waits.
// On Windows those round up to the system timer tick, 15.6 ms by default, unless the process asks
// for a finer one: a 16.7 ms retrace then lands 15.6 or 31.2 ms apart (ticks arrive in uneven
// pairs: stutter), and the DSP's subframe mails, each a sub-millisecond sleep apart, take far longer
// than the 17.5 ms audio frame they belong to (the output runs dry: crackles and repeats). SDL3 no
// longer raises the resolution itself (its own SDL_Delay uses high-resolution waitable timers), so
// the process does it here, for its whole life (Windows drops the request when the process exits).
// Other platforms already sleep precisely.
#if defined(_WIN32)
// Declared here instead of <windows.h>, whose macros clash with SDK names (as in os_thread.cpp).
extern "C" {
__declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int period);
__declspec(dllimport) void* __stdcall GetCurrentProcess(void);
__declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t* name);
__declspec(dllimport) void* __stdcall GetProcAddress(void* module, const char* name);
}

namespace {

bool s_raised = false;

// PROCESS_POWER_THROTTLING_STATE (processthreadsapi.h).
struct PowerThrottlingState {
	unsigned long version;
	unsigned long controlMask;
	unsigned long stateMask;
};
constexpr int kProcessPowerThrottling                  = 4; // PROCESS_INFORMATION_CLASS
constexpr unsigned long kThrottlingCurrentVersion      = 1;
constexpr unsigned long kThrottlingIgnoreTimerResolution = 0x4;

// Windows 11 ignores timeBeginPeriod while the window is minimized or hidden unless the process
// opts out; the game keeps running (and playing sound) there, so it opts out. Looked up at run time:
// older Windows has no such class and simply keeps honouring the request.
void keep_resolution_when_hidden()
{
	using SetInfoFn = int(__stdcall*)(void*, int, void*, unsigned long);
	void* kernel32  = GetModuleHandleW(L"kernel32.dll");
	auto* set       = kernel32 != nullptr ? reinterpret_cast<SetInfoFn>(GetProcAddress(kernel32, "SetProcessInformation")) : nullptr;
	if (set == nullptr) {
		return;
	}
	PowerThrottlingState state{ kThrottlingCurrentVersion, kThrottlingIgnoreTimerResolution, 0 };
	set(GetCurrentProcess(), kProcessPowerThrottling, &state, sizeof(state));
}

} // namespace

extern "C" void p2_host_timer_init(void)
{
	if (!s_raised) {
		s_raised = timeBeginPeriod(1) == 0; // TIMERR_NOERROR
		keep_resolution_when_hidden();
	}
}
#else
extern "C" void p2_host_timer_init(void) { }
#endif
