#include "StatBox.h"

#include "AvApplier.h"
#include "HookSites.h"
#include "MessageBox.h"
#include "Service.h"
#include "TestHooks.h"

#include "tom/stats/core/error.h"
#include "tom/stats/core/stat_box_key.h"
#include "tom/stats/core/stat_box_model.h"
#include "tom/stats/core/stat_box_sections.h"
#include "tom/stats/core/stats_service.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace tom::stats
{
namespace
{
constexpr std::string_view kBoxName = "Stat box";

// The most buttons, one below the other, that fit a message box together with
// a full page of text (Stats plan, S2 result).
constexpr std::size_t kMaxButtons = 10;

// One opening of the box, from its first page until it closes. The answer of
// the shown message box owns it, so it ends with the last box, however that
// one goes away.
struct OpenBox
{
	StatBoxModel model;
	Page         shown;
};

// Touched only inside withService(), whose lock guards it, like every OpenBox.
struct BoxState
{
	std::optional<Tables>  tables;
	std::size_t            linesPerPage = 0;
	StatBoxSections        sections;  // filled by the APIs (A1, A2)
	std::weak_ptr<OpenBox> open;
};
BoxState g_box;

// Set at kDataLoaded, before the sinks that read them are registered.
StatBoxKeys       g_keys;
std::atomic<bool> g_installed{ false };

std::atomic<bool> g_skillsMenuOpen{ false };

void showPage(std::shared_ptr<OpenBox> box, const Page& page);

// What a pressed button did, copied out of withService().
struct Answered
{
	PressResult  result;
	ActorId      player = 0;
	std::int32_t pending = 0;
};

void answer(std::shared_ptr<OpenBox> box, std::size_t button)
{
	auto answered = withService([&](StatsService& service) {
		auto result = box->model.press(button, box->shown);
		if (const auto* page = std::get_if<Page>(&result.next)) {
			box->shown = *page;
		}
		return Answered{ .result = std::move(result), .player = service.player(), .pending = service.pendingPoints() };
	});
	if (!answered) {
		return;
	}
	const auto& result = answered->result;
	if (result.error) {
		SKSE::log::warn("Stat box: button {} changed nothing: {}", button, result.error->message);
	}
	if (!result.deltas.empty()) {
		applyAvDeltas("free point", AvDeltasByActor{ { answered->player, result.deltas } });
	}
	if (const auto* page = std::get_if<Page>(&result.next)) {
		showPage(std::move(box), *page);
		return;
	}
	SKSE::log::info("Stat box: closed, {} free points pending", answered->pending);
}

// The message box has no place for a heading of its own, so it is the first
// line of the text.
std::string messageText(const Page& page)
{
	return page.heading.empty() ? page.text : page.heading + '\n' + page.text;
}

void showPage(std::shared_ptr<OpenBox> box, const Page& page)
{
	MessageBox message{ .name = kBoxName, .text = messageText(page), .buttons = {} };
	message.buttons.reserve(page.buttons.size());
	for (const auto& button : page.buttons) {
		message.buttons.push_back(button.text);
	}
	// If it is not shown, that is logged and the free points stay pending.
	(void)showMessageBox(message, [box = std::move(box)](std::size_t button) { answer(box, button); });
}

// What opening the box gave, copied out of withService(). Without a box, one
// is open already.
struct Opened
{
	std::shared_ptr<OpenBox> box;
	Page                     page;
	std::vector<Error>       errors;
	std::int32_t             pending = 0;
};

Opened buildBox(StatsService& service)
{
	Opened opened{ .box = nullptr, .page = {}, .errors = {}, .pending = service.pendingPoints() };
	if (!g_box.tables || (!g_box.open.expired() && messageBoxWaiting())) {
		return opened;
	}
	const StatBoxLayout layout{ .maxButtons = testMaxButtons(kMaxButtons), .linesPerPage = g_box.linesPerPage };
	StatBoxModel        model(service, *g_box.tables, g_box.sections, layout);
	opened.page = model.page();
	opened.errors = model.errors();
	opened.box = std::make_shared<OpenBox>(OpenBox{ .model = std::move(model), .shown = opened.page });
	g_box.open = opened.box;
	return opened;
}

void buildAndShow(std::string_view cause)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	auto       opened = withService(buildBox);
	if (!opened) {
		return;
	}
	for (const auto& error : opened->errors) {
		SKSE::log::error("Stat box: {}; the section shows its stats", error.message);
	}
	if (opened->box == nullptr) {
		SKSE::log::info("Stat box ({}): open already on thread {}; its next button shows the {} free points pending",
			cause, thread, opened->pending);
		return;
	}
	SKSE::log::info("Stat box ({}): opens on thread {}, {} free points pending", cause, thread, opened->pending);
	showPage(std::move(opened->box), opened->page);
}

// The SKSE key code of the button, or nullopt for a mouse button and other
// devices.
std::optional<std::uint32_t> keyCode(const RE::ButtonEvent& button)
{
	switch (button.GetDevice()) {
	case RE::INPUT_DEVICE::kKeyboard:
		return button.GetIDCode();
	case RE::INPUT_DEVICE::kGamepad:
		return SKSE::InputMap::GamepadMaskToKeycode(button.GetIDCode());
	default:
		return std::nullopt;
	}
}

// Opens the box when its key goes down in the skills menu.
void onButton(const RE::ButtonEvent& button)
{
	const auto code = button.IsDown() ? keyCode(button) : std::nullopt;
	if (!code) {
		return;
	}
	const auto* const controls = RE::ControlMap::GetSingleton();
	const KeyContext  context{ .skillsMenuOpen = g_skillsMenuOpen,
		.typing = controls != nullptr && controls->GetRuntimeData().textEntryCount > 0,
		.messageBoxWaiting = messageBoxWaiting() };
	testLogKey(button, *code, context);
	if (opensStatBox(*code, g_keys, context)) {
		openStatBox("key");
	}
}

class Sinks final :
    public RE::BSTEventSink<RE::InputEvent*>,
    public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
	RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override
	{
		const RE::InputEvent* event = events != nullptr ? *events : nullptr;
		for (; event != nullptr; event = event->next) {
			if (const auto* button = event->AsButtonEvent()) {
				onButton(*button);
			}
		}
		return RE::BSEventNotifyControl::kContinue;
	}

	RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* event,
		RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
	{
		if (event != nullptr && std::string_view{ event->menuName.c_str() } == RE::StatsMenu::MENU_NAME) {
			g_skillsMenuOpen = event->opening;
		}
		return RE::BSEventNotifyControl::kContinue;
	}
};

Sinks g_sinks;

// Address Library IDs (AE) that CommonLibSSE-NG looks up for the sinks:
// BSInputDeviceManager::GetSingleton() and ControlMap::GetSingleton().
constexpr std::array kSinkIds{ library_ids::kUiGetSingleton, REL::ID{ 402776 }, REL::ID{ 400863 } };

// Registers the two sinks, or neither; fails with the reason for the log.
std::expected<void, std::string> registerSinks(const AddressLookup& ids)
{
	if (auto known = ids.requireWithSink(kSinkIds); !known) {
		return known;
	}
	auto* const ui = RE::UI::GetSingleton();
	auto* const input = RE::BSInputDeviceManager::GetSingleton();
	if (ui == nullptr || input == nullptr) {
		return std::unexpected("the game has no UI or no input devices");
	}
	ui->AddEventSink<RE::MenuOpenCloseEvent>(&g_sinks);
	input->AddEventSink<RE::InputEvent*>(&g_sinks);
	return {};
}
}

void configureStatBox(const Settings& settings, Tables tables)
{
	g_keys = StatBoxKeys{ .key = settings.statBoxKey, .gamepadButton = settings.statBoxGamepadButton };
	withService([&](const StatsService& /*service*/) {
		g_box.tables = std::move(tables);
		g_box.linesPerPage = static_cast<std::size_t>(settings.statBoxLinesPerPage);
	});
}

void installStatBox(const AddressLookup& ids)
{
	const auto configured = withService([](const StatsService& /*service*/) { return g_box.tables.has_value(); });
	if (!configured.value_or(false)) {
		SKSE::log::warn("Stat box: there is no stats service; the box is off this session");
		return;
	}
	auto ready = checkMessageBoxes(ids);
	if (ready) {
		ready = registerSinks(ids);
	}
	if (!ready) {
		SKSE::log::error("Stat box: {}; the box is off this session, and free points stay pending", ready.error());
		return;
	}
	g_installed = true;
	SKSE::log::info("Stat box: opens with key {} or gamepad button {} in the skills menu; installed on thread {}",
		g_keys.key, g_keys.gamepadButton, REX::W32::GetCurrentThreadId());
}

void openStatBox(std::string_view cause)
{
	if (!g_installed) {
		SKSE::log::warn("Stat box ({}): not opened, the box is off this session; free points stay pending", cause);
		return;
	}
	try {
		buildAndShow(cause);
	} catch (const std::exception& error) {
		SKSE::log::error("Stat box ({}): not opened: {}", cause, error.what());
	}
}
}
