// Android: an app's stdout and stderr go nowhere, and most of the port's diagnostics are fprintf
// calls. mppm_android_redirect_stdio() sends both to logcat (tag "mppm"), one line per entry.
// Plain C and a fixed buffer: no allocation from the game's heaps (docs/ANDROID.md).
#if defined(__ANDROID__)

#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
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
		if (n < 0 && errno == EINTR) {
			continue; // a signal, not the end: stopping here would leave the writers blocked on a full pipe
		}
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
	close(sReadFd);
	sReadFd = -1;
	return nullptr;
}

} // namespace

extern "C" void mppm_android_redirect_stdio()
{
	if (sReadFd >= 0) {
		return;
	}
	int fds[2];
	if (pipe2(fds, O_CLOEXEC) != 0) {
		return;
	}
	// The reader first: stdout and stderr must never point at a pipe nobody drains.
	sReadFd = fds[0];
	pthread_t thread;
	if (pthread_create(&thread, nullptr, pump, nullptr) != 0) {
		close(fds[0]);
		close(fds[1]);
		sReadFd = -1;
		return;
	}
	pthread_detach(thread);
	fflush(stdout);
	fflush(stderr);
	setvbuf(stdout, nullptr, _IOLBF, 0);
	setvbuf(stderr, nullptr, _IONBF, 0);
	const bool redirected = dup2(fds[1], STDOUT_FILENO) >= 0 && dup2(fds[1], STDERR_FILENO) >= 0;
	if (fds[1] != STDOUT_FILENO && fds[1] != STDERR_FILENO) {
		close(fds[1]); // the reader sees end-of-file only once every copy of the write end is closed
	}
	if (!redirected) {
		__android_log_write(ANDROID_LOG_WARN, "mppm", "stdout/stderr could not be sent to logcat");
	}
}

#endif
