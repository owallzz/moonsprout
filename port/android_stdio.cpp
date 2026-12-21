// Android: an app's stdout and stderr go nowhere, and most of the port's diagnostics are fprintf
// calls. mppm_android_redirect_stdio() sends both to logcat (tag "mppm"), one line per entry.
// Plain C and a fixed buffer: no allocation from the game's heaps (docs/ANDROID.md).
#if defined(__ANDROID__)

#include <android/log.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace {

int sReadFd = -1;

void* pump(void*)
{
	char line[1024];
	size_t used = 0;
	char chunk[512];
	for (;;) {
		const ssize_t n = read(sReadFd, chunk, sizeof(chunk));
		if (n <= 0) {
			break;
		}
		for (ssize_t i = 0; i < n; i++) {
			const char c = chunk[i];
			if (c == '\n' || used == sizeof(line) - 1) {
				line[used] = '\0';
				__android_log_write(ANDROID_LOG_INFO, "mppm", line);
				used = 0;
				if (c == '\n') {
					continue;
				}
			}
			line[used++] = c;
		}
	}
	if (used > 0) {
		line[used] = '\0';
		__android_log_write(ANDROID_LOG_INFO, "mppm", line);
	}
	return nullptr;
}

} // namespace

extern "C" void mppm_android_redirect_stdio()
{
	if (sReadFd >= 0) {
		return;
	}
	int fds[2];
	if (pipe(fds) != 0) {
		return;
	}
	setvbuf(stdout, nullptr, _IOLBF, 0);
	setvbuf(stderr, nullptr, _IONBF, 0);
	dup2(fds[1], STDOUT_FILENO);
	dup2(fds[1], STDERR_FILENO);
	close(fds[1]);
	sReadFd = fds[0];
	pthread_t thread;
	if (pthread_create(&thread, nullptr, pump, nullptr) == 0) {
		pthread_detach(thread);
	}
}

#endif
