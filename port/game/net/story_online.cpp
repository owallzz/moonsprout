// Online co-op story (docs/COOP_STORY.md): the start barrier at the file select, and the memory card.
// Host-only file, built into the game library (not in the matching build).
//
// The card. Every machine plays on a copy of the host's save, on a card of its own that holds nothing
// else, so the file select, the save screen and free space look the same everywhere. The game talks to
// its card through a thread and looks at the result whenever it is ready; here the main thread waits for
// that thread first, so the result arrives on the same tick everywhere.
#include "Game/Data.h"
#include "Game/MemoryCard/Mgr.h"
#include "JSystem/JFramework/JFWSystem.h"
#include "JSystem/JKernel/JKRThread.h"
#include "Dolphin/os.h"
#include "System.h"
#include "p2_host.h"

#include <stdio.h>
#include <chrono>
#include <thread>

extern "C" void p2_host_block_begin(); // port/sdk/os_thread.cpp: other game threads may run between
extern "C" void p2_host_block_end();

namespace {

bool on_main_thread()
{
	return JFWSystem::mainThread != nullptr && OSGetCurrentThread() == JFWSystem::mainThread->getThreadRecord();
}

void wait_a_little()
{
	p2_host_block_begin();
	std::this_thread::sleep_for(std::chrono::microseconds(50));
	p2_host_block_end();
}

} // namespace

extern "C" int p2_net_card_try_lock(OSMutex* mutex)
{
	if (!p2_net_story() || !on_main_thread() || sys == nullptr || sys->mCardMgr == nullptr) return OSTryLockMutex(mutex);
	if (mutex->thread == OSGetCurrentThread()) return OSTryLockMutex(mutex); // held already: nothing else can run
	volatile int* queued = (volatile int*)&sys->mCardMgr->mIsCard;
	while (true) {
		if (*queued == 0 && OSTryLockMutex(mutex)) {
			if (*queued == 0) return TRUE;
			OSUnlockMutex(mutex);
		}
		wait_a_little();
	}
}

extern "C" void p2_net_card_done(void)
{
	if (p2_net_story()) p2_net_story_written();
}

extern "C" void p2_net_story_card(void)
{
	static bool sDone = false;
	if (!p2_net_story() || sDone) return;
	sDone = true;

	Game::MemoryCard::Mgr* card = sys->mCardMgr;
	card->checkStatus(); // waits until the boot's own card commands are done
	if (!p2_net_story_mount()) {
		p2_net_abort_run("the co-op story's memory card could not be set up");
		return;
	}
	card->cardMount();

	// What the options block of a save holds is partly the player's (sound, rumble, language) and partly
	// the save's (records, the last file used). The first stays, the second is the host's everywhere.
	Game::CommonSaveData::Mgr* data = sys->mPlayData;
	const u8 sound = data->mSoundMode, music = data->mMusicVol, se = data->mSeVol, rumble = data->mIsRumble,
	         ruby = data->mIsRubyFont, deflicker = data->mUseDeflicker, language = data->mLanguage;
	data->setDefault();
	card->loadGameOption();
	card->checkStatus();
	data->mSoundMode    = sound;
	data->mMusicVol     = music;
	data->mSeVol        = se;
	data->mIsRumble     = rumble;
	data->mIsRubyFont   = ruby;
	data->mUseDeflicker = deflicker;
	data->mLanguage     = language;
	data->setup();
	printf("mppm: net: story card ready (status %u)\n", (unsigned)card->checkStatus());
	fflush(stdout);
}

extern "C" void p2_net_story_begin(void)
{
	if (p2_net_story() && !p2_net_session_active()) p2_net_session_begin();
}

extern "C" int p2_net_story_quit(void)
{
	if (!p2_net_story()) return 0;
	if (p2_net_quit_to_menu()) return 1;
	p2_net_story_end(); // a command-line run has no start menu to go back to
	return 1;
}
