#include "MessageBox.h"

#include "HookSites.h"
#include "TestHooks.h"

#include <array>
#include <cstdint>
#include <exception>
#include <utility>

namespace tom::stats
{
namespace
{
// Address Library IDs (AE) that CommonLibSSE-NG looks up for a message box:
// MessageDataFactoryManager::GetSingleton(), InterfaceStrings::GetSingleton(),
// MessageBoxMenu::QueueMessage() and the queue of MessageBoxMenu, whose
// strings and buttons come from the MemoryManager of kAddEventSink.
constexpr std::array kMessageBoxIds{ REL::ID{ 52875 }, REL::ID{ 400446 }, REL::ID{ 52271 }, REL::ID{ 406362 } };

// The game owns it through the box, and destroys it with the box.
class Callback final : public RE::IMessageBoxCallback
{
public:
	Callback(std::string_view name, MessageBoxAnswer answer) :
		name_(name), answer_(std::move(answer))
	{}

	Callback(const Callback&) = delete;
	Callback& operator=(const Callback&) = delete;

	~Callback() override
	{
		if (!answered_) {
			testLogBoxUnanswered(name_);
		}
	}

	void Run(std::uint8_t button) override
	{
		answered_ = true;
		testLogBoxAnswer(name_, button);
		// Nothing may escape into the game.
		try {
			answer_(button);
		} catch (const std::exception& error) {
			SKSE::log::error("{}: the answer {} failed: {}", name_, button, error.what());
		}
	}

private:
	std::string_view name_;
	MessageBoxAnswer answer_;
	bool             answered_ = false;
};

RE::MessageBoxData* createData()
{
	const auto* const strings = RE::InterfaceStrings::GetSingleton();
	const auto* const factories = RE::MessageDataFactoryManager::GetSingleton();
	if (strings == nullptr || factories == nullptr) {
		return nullptr;
	}
	const auto* const creator = factories->GetCreator<RE::MessageBoxData>(strings->messageBoxData);
	return creator != nullptr ? creator->Create() : nullptr;
}
}

std::expected<void, std::string> checkMessageBoxes(const AddressLookup& ids)
{
	return ids.requireWithSink(kMessageBoxIds);
}

bool showMessageBox(const MessageBox& box, MessageBoxAnswer answer)
{
	auto  callback = RE::make_smart<Callback>(box.name, std::move(answer));
	auto* data = createData();
	if (data == nullptr) {
		SKSE::log::error("{}: the game gave no message box to fill; it is not shown", box.name);
		return false;
	}
	data->bodyText = box.text.c_str();
	for (const auto& button : box.buttons) {
		data->buttonText.push_back(RE::BSString(button.c_str()));
	}
	data->verticalButtons = true;
	data->callback = std::move(callback);
	testLogBox(box, *data);
	// The data is the game's from here on.
	RE::MessageBoxMenu::QueueMessage(data);
	return true;
}

bool messageBoxWaiting()
{
	return RE::MessageBoxMenu::GetQueueSize() > 0;
}
}
