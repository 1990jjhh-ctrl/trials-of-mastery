#include "StatBox.h"

#include "AvApplier.h"
#include "HookSites.h"
#include "MessageBox.h"
#include "Service.h"
#include "StatMenu.h"
#include "TestHooks.h"

#include "tom/stats/core/error.h"
#include "tom/stats/core/stat_box_key.h"
#include "tom/stats/core/stat_box_model.h"
#include "tom/stats/core/stat_box_sections.h"
#include "tom/stats/core/stats_service.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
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

// What shows the pages (ST-24).
enum class Display
{
	Menu,        // the plugin's own (StatMenu.h)
	MessageBox,  // the game's, if the menu cannot be used
};

// The most buttons of a page. In a message box, as many as fit one below the
// other together with a full page of text (Stats plan, S2 result); in the menu,
// 14 rows and "Back" (S11 result).
constexpr std::size_t kMaxButtonsMenu = 15;
constexpr std::size_t kMaxButtonsMessageBox = 10;

// The most lines that the menu shows at its largest height, also when the INI
// asks for more (Stats plan, assumption 21).
constexpr std::size_t kMaxLinesMenu = 20;

// One opening of the box, from its first page until it closes. What answers the
// shown page owns it, so it ends with the last page, however that one goes away.
struct OpenBox
{
	StatBoxModel model;
	Page         shown;
	Display      display = Display::Menu;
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

// What can show the box. The menu turns unusable for the session when its movie
// cannot be used, which shows only when it opens.
std::atomic<bool> g_menuUsable{ false };
std::atomic<bool> g_messageBoxesUsable{ false };

std::atomic<bool> g_skillsMenuOpen{ false };

// What to show the box with now, or nullopt if nothing can be used.
std::optional<Display> usableDisplay()
{
	if (g_menuUsable) {
		return Display::Menu;
	}
	return g_messageBoxesUsable ? std::optional{ Display::MessageBox } : std::nullopt;
}

// Whether a message box, of any mod, waits for its answer.
bool anyMessageBoxWaiting()
{
	return g_messageBoxesUsable && messageBoxWaiting();
}

bool showPage(std::shared_ptr<OpenBox> box, MenuView view);

// What a pressed button did, copied out of withService().
struct Answered
{
	PressResult       result;
	std::vector<Page> pages;  // all of the overview or list shown next
	ActorId           player = 0;
	std::int32_t      pending = 0;
};

void answer(std::shared_ptr<OpenBox> box, std::size_t button)
{
	auto answered = withService([&](StatsService& service) {
		auto result = box->model.press(button, box->shown);
		if (const auto* page = std::get_if<Page>(&result.next)) {
			box->shown = *page;
		}
		return Answered{ .result = std::move(result),
			.pages = box->model.pages(),
			.player = service.player(),
			.pending = service.pendingPoints() };
	});
	if (!answered) {
		return;
	}
	auto& result = answered->result;
	if (result.error) {
		SKSE::log::warn("Stat box: button {} changed nothing: {}", button, result.error->message);
	}
	if (!result.deltas.empty()) {
		applyAvDeltas("free point", AvDeltasByActor{ { answered->player, result.deltas } });
	}
	if (auto* const page = std::get_if<Page>(&result.next)) {
		// If it is not shown, that is logged and the free points stay pending.
		(void)showPage(std::move(box),
			{ .page = std::move(*page), .all = std::move(answered->pages), .change = result.change });
		return;
	}
	SKSE::log::info("Stat box: closed, {} free points pending", answered->pending);
}

// The menu's movie cannot be used: a message box takes its place, from the
// first page on, since the model was made for the size of the menu.
void onMenuFailed()
{
	g_menuUsable = false;
	// The callbacks of the menu still own its box.
	withService([](const StatsService& /*service*/) { g_box.open.reset(); });
	SKSE::log::error("Stat box: the stat menu cannot be used; it is not tried again this session");
	openStatBox("the stat menu failed");
}

void onMenuGone()
{
	const auto pending = withService([](const StatsService& service) { return service.pendingPoints(); });
	SKSE::log::info("Stat box: the stat menu went away without a press, {} free points pending", pending.value_or(0));
}

bool showInMenu(std::shared_ptr<OpenBox> box, MenuView view)
{
	return showStatMenu(std::move(view),
		{ .pressed = [box = std::move(box)](std::size_t button) { answer(box, button); },
			.failed = onMenuFailed,
			.closed = onMenuGone });
}

bool showInMessageBox(std::shared_ptr<OpenBox> box, const Page& page)
{
	MessageBox message{ .name = kBoxName, .text = messageText(page), .buttons = {} };
	message.buttons.reserve(page.buttons.size());
	for (const auto& button : page.buttons) {
		message.buttons.push_back(button.text);
	}
	return showMessageBox(message, [box = std::move(box)](std::size_t button) { answer(box, button); });
}

// Shows the page where the box is shown; false, logged, if that fails.
bool showPage(std::shared_ptr<OpenBox> box, MenuView view)
{
	if (box->display == Display::Menu) {
		return showInMenu(std::move(box), std::move(view));
	}
	return showInMessageBox(std::move(box), view.page);
}

// What the game shows as the box is to open, asked before withService().
struct Screen
{
	Display display = Display::Menu;
	bool    menuOpen = false;
	bool    messageBoxWaiting = false;
};

// What opening the box gave, copied out of withService(). Without a box, one
// is open already.
struct Opened
{
	std::shared_ptr<OpenBox> box;
	std::weak_ptr<OpenBox>   before;  // what g_box.open held until then
	MenuView                 view;
	std::vector<Error>       errors;
	std::int32_t             pending = 0;
	bool                     closing = false;  // the one that is open is about to close
};

StatBoxLayout layoutFor(Display display)
{
	if (display == Display::MessageBox) {
		return { .maxButtons = testMaxButtons(kMaxButtonsMessageBox), .linesPerPage = g_box.linesPerPage };
	}
	return { .maxButtons = testMaxButtons(kMaxButtonsMenu),
		.linesPerPage = (std::min)(g_box.linesPerPage, kMaxLinesMenu) };
}

Opened buildBox(StatsService& service, const Screen& screen)
{
	Opened opened{ .box = nullptr, .before = g_box.open, .view = {}, .errors = {}, .pending = service.pendingPoints() };
	if (!g_box.tables || screen.menuOpen || (!g_box.open.expired() && screen.messageBoxWaiting)) {
		opened.closing = g_box.open.expired();
		return opened;
	}
	StatBoxModel model(service, *g_box.tables, g_box.sections, layoutFor(screen.display));
	opened.view = { .page = model.page(), .all = model.pages() };
	opened.errors = model.errors();
	opened.box = std::make_shared<OpenBox>(
		OpenBox{ .model = std::move(model), .shown = opened.view.page, .display = screen.display });
	g_box.open = opened.box;
	return opened;
}

void logOpenAlready(std::string_view cause, const Opened& opened)
{
	const auto thread = REX::W32::GetCurrentThreadId();
	if (opened.closing) {
		SKSE::log::info("Stat box ({}): not opened on thread {}, the stat menu is closing; {} free points stay pending",
			cause, thread, opened.pending);
		return;
	}
	SKSE::log::info("Stat box ({}): open already on thread {}; its next button shows the {} free points pending",
		cause, thread, opened.pending);
}

void buildAndShow(std::string_view cause, Display display)
{
	const Screen screen{ .display = display,
		.menuOpen = statMenuOpen(),
		.messageBoxWaiting = anyMessageBoxWaiting() };
	auto         opened = withService([&](StatsService& service) { return buildBox(service, screen); });
	if (!opened) {
		return;
	}
	for (const auto& error : opened->errors) {
		SKSE::log::error("Stat box: {}; the section shows its stats", error.message);
	}
	if (opened->box == nullptr) {
		logOpenAlready(cause, *opened);
		return;
	}
	SKSE::log::info("Stat box ({}): opens as a {} on thread {}, {} free points pending", cause,
		display == Display::Menu ? "stat menu" : "message box", REX::W32::GetCurrentThreadId(), opened->pending);
	if (showPage(opened->box, std::move(opened->view))) {
		return;
	}
	// Another thread opened the box in between, or it cannot be shown; the free
	// points stay pending.
	withService([&](const StatsService& /*service*/) {
		if (g_box.open.lock() == opened->box) {
			g_box.open = opened->before;
		}
	});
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
		.messageBoxWaiting = anyMessageBoxWaiting() || statMenuOpen() };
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

// Finds out what can show the box, and logs what cannot. Fails with the reason
// for the log if nothing can.
std::expected<void, std::string> prepareDisplays(const AddressLookup& ids)
{
	const auto menu = registerStatMenu(ids);
	const auto messageBoxes = checkMessageBoxes(ids);
	g_menuUsable = menu.has_value();
	g_messageBoxesUsable = messageBoxes.has_value();
	if (!menu && !messageBoxes) {
		return std::unexpected(std::format("neither the stat menu ({}) nor a message box ({}) can be used", menu.error(),
			messageBoxes.error()));
	}
	if (!menu) {
		SKSE::log::error("Stat box: no stat menu: {}; the box is a message box this session", menu.error());
	}
	if (!messageBoxes) {
		SKSE::log::error("Stat box: no message boxes: {}; none can take the stat menu's place", messageBoxes.error());
	}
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
	auto ready = prepareDisplays(ids);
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
	const auto display = usableDisplay();
	if (!display) {
		SKSE::log::error("Stat box ({}): not opened, nothing can show it; free points stay pending", cause);
		return;
	}
	try {
		buildAndShow(cause, *display);
	} catch (const std::exception& error) {
		SKSE::log::error("Stat box ({}): not opened: {}", cause, error.what());
	}
}
}
