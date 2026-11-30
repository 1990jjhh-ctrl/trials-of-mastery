// SKSE entry point of the Stats plugin.

#include "HookSites.h"
#include "Messaging.h"
#include "Serialization.h"
#include "TestHooks.h"

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	// Opens Documents/My Games/Skyrim Special Edition/SKSE/<plugin name>.log.
	// The trampoline holds a jump for each replaced 5-byte call: two of the
	// level-up hook and two of the skill XP hooks, whichever are installed.
	SKSE::Init(a_skse, { .trampoline = true, .trampolineSize = 4 * tom::stats::kNearCallJumpSize });
	SKSE::log::info("{} {} loading on Skyrim {}", SKSE::GetPluginName(),
		SKSE::GetPluginVersion().string("."), a_skse->RuntimeVersion().string("."));
	tom::stats::testLogBuild();

	if (!tom::stats::registerMessageListener()) {
		SKSE::log::critical("Could not register the SKSE message listener");
		return false;
	}
	tom::stats::registerSerialization();
	return true;
}
