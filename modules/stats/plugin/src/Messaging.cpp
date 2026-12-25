#include "Messaging.h"

#include "ActorLifecycle.h"
#include "CsfSkills.h"
#include "GameConfig.h"
#include "HookSites.h"
#include "LevelUpHook.h"
#include "LevelUps.h"
#include "SkillTraining.h"
#include "SkillXp.h"
#include "TestHooks.h"

#include <cstdint>
#include <string_view>

namespace tom::stats
{
namespace
{
using Messaging = SKSE::MessagingInterface;

std::string_view messageName(std::uint32_t type)
{
	switch (type) {
	case Messaging::kPostLoad:
		return "kPostLoad";
	case Messaging::kPostPostLoad:
		return "kPostPostLoad";
	case Messaging::kPreLoadGame:
		return "kPreLoadGame";
	case Messaging::kPostLoadGame:
		return "kPostLoadGame";
	case Messaging::kSaveGame:
		return "kSaveGame";
	case Messaging::kDeleteGame:
		return "kDeleteGame";
	case Messaging::kInputLoaded:
		return "kInputLoaded";
	case Messaging::kNewGame:
		return "kNewGame";
	case Messaging::kDataLoaded:
		return "kDataLoaded";
	default:
		return "unknown";
	}
}

void onDataLoaded()
{
	loadConfigurationAndService();
	registerRaceChangeSinks();
	const AddressLookup ids;
	registerLevelUpDiagnostics(ids);
	installLevelUpHandling(ids);
	registerSkillIncreaseSink(ids);
	installSkillXpHooks(ids);
	installCsfSkillHooks(ids);
	testRegisterCsfCommands();
}

void onMessage(Messaging::Message* message)
{
	SKSE::log::info("SKSE message {} ({})", messageName(message->type), message->type);
	switch (message->type) {
	case Messaging::kPostLoad:
		registerCsfListener();
		return;
	case Messaging::kDataLoaded:
		onDataLoaded();
		return;
	case Messaging::kNewGame:
		onNewGame();
		return;
	case Messaging::kPostLoadGame:
		// SKSE passes whether the load succeeded as the data pointer itself.
		if (message->data == nullptr) {
			SKSE::log::warn("The load failed; the actors are not renewed");
			return;
		}
		onPostLoadGame();
		return;
	default:
		return;
	}
}
}

bool registerMessageListener()
{
	return SKSE::GetMessagingInterface()->RegisterListener(onMessage);
}
}
