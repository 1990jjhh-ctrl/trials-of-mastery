#include "StatMenu.h"

#include "HookSites.h"
#include "TestHooks.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>

namespace tom::stats
{
namespace
{
// Under Interface/, where the game also looks for it without the folder and
// the extension.
constexpr const char* kMovie = "trials-of-mastery/stat-menu";
constexpr const char* kMovieFile = "Interface/trials-of-mastery/stat-menu.swf";

// Above the skills menu (3), below a message box (10).
constexpr std::int8_t kDepth = 5;

// How long a press is ignored after a page appeared, since it was meant for the
// page before (ST-24; Stats plan, assumption 21). Longer for a button that
// spends a point on a page that has just opened or turned.
constexpr std::chrono::milliseconds kPressPause{ 200 };
constexpr std::chrono::milliseconds kPressPauseNewStat{ 400 };

// Address Library IDs (AE) that CommonLibSSE-NG looks up for the menu, besides
// those of a sink, whose MemoryManager also holds the game's menu map.
constexpr std::array kMenuIds{
	library_ids::kUiGetSingleton,
	REL::ID{ 400445 },  // UIMessageQueue::GetSingleton()
	REL::ID{ 13631 },   // UIMessageQueue::AddMessage()
	REL::ID{ 69161 },   // BSFixedString, its constructor
	REL::ID{ 69192 },   // BSFixedString, its release
	REL::ID{ 412058 },  // Scaleform's heap, which holds the menu
	REL::ID{ 82562 },   // GString, for the names of the callbacks
	REL::ID{ 402775 },  // BSScaleformManager::GetSingleton()
	REL::ID{ 82325 },   // BSScaleformManager::LoadMovie()
	REL::ID{ 82411 },   // BSScaleformManager::FileExists()
	REL::ID{ 402776 },  // BSInputDeviceManager::GetSingleton(), in IMenu::RefreshPlatform()
	REL::ID{ 400446 },  // InterfaceStrings::GetSingleton(), there too
	REL::ID{ 403551 },  // MenuCursor::GetSingleton()
};

struct Request
{
	MenuView      view;
	MenuCallbacks callbacks;
};

// What showStatMenu() and the menu share. The mutex is never held while the
// game or a callback runs.
struct State
{
	std::mutex mutex;
	bool       registered = false;
	bool       open = false;
	// The view to show next: the first one until the game has created the menu,
	// then the one that `pressed` shows.
	std::optional<Request> next;
	// The thread that runs `pressed`, until it has shown a view.
	std::optional<std::uint32_t> pressThread;
};
State g_state;

std::optional<Request> takeNext()
{
	const std::scoped_lock lock(g_state.mutex);
	return std::exchange(g_state.next, std::nullopt);
}

// Runs `pressed` and returns the view it showed, if any.
std::optional<Request> nextAfter(const MenuCallbacks& callbacks, std::size_t button)
{
	{
		const std::scoped_lock lock(g_state.mutex);
		g_state.pressThread = REX::W32::GetCurrentThreadId();
	}
	try {
		callbacks.pressed(button);
	} catch (const std::exception& error) {
		SKSE::log::error("Stat menu: the answer to button {} failed: {}", button, error.what());
	}
	{
		const std::scoped_lock lock(g_state.mutex);
		g_state.pressThread.reset();
	}
	return takeNext();
}

bool opensPage(PageChange change)
{
	return change == PageChange::Opened || change == PageChange::Turned;
}

// The number from the movie as an index below `size`. It can also be -1, for no
// button, or no number at all.
std::optional<std::size_t> indexBelow(std::size_t size, double number)
{
	if (!(number >= 0.0 && number < static_cast<double>(size))) {
		return std::nullopt;
	}
	return static_cast<std::size_t>(number);
}

// The arguments of a page, as the movie's script describes them. They refer to
// the page's texts.
void addPage(std::vector<RE::GFxValue>& args, const Page& page)
{
	static const TextLine kNothing;
	const auto            addLine = [&](const TextLine& line) {
		args.emplace_back(line.name.c_str());
		args.emplace_back(line.rest.c_str());
	};
	args.emplace_back(page.layout == PageLayout::List ? "list" : "overview");
	args.emplace_back(page.heading.c_str());
	args.emplace_back(static_cast<double>(page.lines.size()));
	args.emplace_back(static_cast<double>(page.buttons.size()));
	for (const auto& line : page.lines) {
		addLine(line);
	}
	for (const auto& button : page.buttons) {
		const auto& row = button.row;
		args.emplace_back(row ? row->button.c_str() : button.text.c_str());
		addLine(row ? row->detail : kNothing);
	}
}

// Why the movie cannot be used, for the log.
std::string_view movieProblem(bool loaded)
{
	if (loaded) {
		return "it is not the stat menu's, or not whole";
	}
	return RE::BSScaleformManager::FileExists(kMovieFile) ? "the game cannot load it" : "it is missing";
}

class StatMenu final : public RE::IMenu
{
public:
	StatMenu()
	{
		depthPriority = kDepth;
		inputContext = Context::kMenuMode;
		menuFlags.set(Flag::kPausesGame, Flag::kUsesCursor, Flag::kUpdateUsesCursor, Flag::kModal);
		auto* const scaleform = RE::BSScaleformManager::GetSingleton();
		const bool  loaded = scaleform != nullptr && scaleform->LoadMovie(this, uiMovie, kMovie);
		// The game also loads a file that is cut off, or another movie; only ours
		// has this function.
		usable_ = loaded && uiMovie && uiMovie->IsAvailable("_root.ShowPage");
		if (!usable_) {
			SKSE::log::error("Stat menu: Data/{} cannot be used: {}", kMovieFile, movieProblem(loaded));
		}
	}

	// Every way out of the menu ends here, also that of a movie that cannot be
	// used.
	~StatMenu() override
	{
		{
			const std::scoped_lock lock(g_state.mutex);
			g_state.open = false;
		}
		if (!callbacks_) {
			return;
		}
		try {
			failed_ ? callbacks_->failed() : callbacks_->closed();
		} catch (const std::exception& error) {
			SKSE::log::error("Stat menu: what follows its end failed: {}", error.what());
		}
	}

	StatMenu(const StatMenu&) = delete;
	StatMenu& operator=(const StatMenu&) = delete;

	// The game uses the result unchecked (82082), so it is never nullptr.
	static RE::IMenu* create()
	{
		return new StatMenu();
	}

	void Accept(CallbackProcessor* processor) override
	{
		processor->Process("press", onPress);
		processor->Process("cancel", onCancel);
	}

	RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& message) override
	{
		switch (*message.type) {
		case RE::UI_MESSAGE_TYPE::kShow:
			// The game destroys a menu that ignores this message, and tells nobody
			// that it opened.
			return open() ? RE::UI_MESSAGE_RESULTS::kHandled : RE::UI_MESSAGE_RESULTS::kIgnore;
		case RE::UI_MESSAGE_TYPE::kUserEvent:
			// The movie gets the keys themselves.
			return RE::UI_MESSAGE_RESULTS::kHandled;
		default:
			return IMenu::ProcessMessage(message);
		}
	}

	// As the game's own (82307). CommonLibSSE-NG's gives the movie the current
	// time in place of the interval.
	void AdvanceMovie(float interval, std::uint32_t /*currentTime*/) override
	{
		// Any modal menu that closes clears this, also a message box above this
		// menu, and the journal and the skills menu would get input again (52200).
		if (auto* const ui = RE::UI::GetSingleton(); ui != nullptr && OnStack()) {
			ui->modal = true;
		}
		if (uiMovie) {
			uiMovie->Advance(interval);
		}
	}

private:
	// Shows the first view; false if there is none or it cannot be shown.
	bool open()
	{
		auto request = takeNext();
		if (!request) {
			return false;
		}
		request->view.change = PageChange::Opened;  // the movie has no panel yet
		callbacks_ = std::move(request->callbacks);
		if (usable_) {
			placeMouse();
		}
		failed_ = !usable_ || !show(std::move(request->view));
		return !failed_;
	}

	// Tells the movie where the mouse is, which the game does only once it moves:
	// a click before that would be lost.
	void placeMouse();

	// Shows the view in place of the last one; false, logged, if that fails.
	bool show(MenuView view)
	{
		try {
			return showInMovie(std::move(view));
		} catch (const std::exception& error) {
			SKSE::log::error("Stat menu: a page cannot be shown: {}", error.what());
			return false;
		}
	}

	bool showInMovie(MenuView view);
	// The button to highlight on a page that took the place of itself: the one
	// that has the highlight.
	[[nodiscard]] std::size_t keptFocus(const Page& page) const;
	bool                      call(const char* function, const std::vector<RE::GFxValue>& args);

	// How long the page has been on screen.
	[[nodiscard]] std::chrono::milliseconds shownFor() const;

	void press(double number);
	void answer(std::size_t button);
	// Asks the game to close the menu, which it does later.
	void close();

	static StatMenu& of(const RE::FxDelegateArgs& args)
	{
		return *static_cast<StatMenu*>(args.GetHandler());
	}

	static void onPress(const RE::FxDelegateArgs& args)
	{
		of(args).press(args.GetArgCount() > 0 && args[0].IsNumber() ? args[0].GetNumber() : -1.0);
	}

	static void onCancel(const RE::FxDelegateArgs& args)
	{
		of(args).answer(of(args).page_.cancelButton);
	}

	bool usable_ = false;
	bool failed_ = false;
	// Whether the game has been asked to close the menu.
	bool closing_ = false;
	// Those of the view shown, until one of them is called.
	std::optional<MenuCallbacks> callbacks_;

	Page       page_;
	PageChange change_ = PageChange::Opened;
	// When the page appeared.
	std::chrono::steady_clock::time_point shownAt_;
};

void StatMenu::placeMouse()
{
	const auto* const cursor = RE::MenuCursor::GetSingleton();
	if (cursor == nullptr) {
		return;
	}
	// The game passes a movement on with the same numbers (52243, 82703).
	const auto& position = cursor->GetRuntimeData();
	uiMovie->NotifyMouseState(position.cursorPosX, position.cursorPosY, 0);
	// The movie takes the position over only as it advances (83913). Before the
	// first page, so that the page sees a mouse that rests, and the highlight
	// stays on the first button.
	uiMovie->Advance(0.0F);
	testLogMenuMouse(*cursor, *uiMovie);
}

bool StatMenu::showInMovie(MenuView view)
{
	const bool opens = opensPage(view.change);
	if (opens) {
		std::vector<RE::GFxValue> pages;
		for (const auto& page : view.all) {
			addPage(pages, page);
		}
		if (!call("_root.FitPages", pages)) {
			return false;
		}
		testLogMenuFit(view, pages.size(), *uiMovie);
	}
	const auto                focus = opens ? 0 : keptFocus(view.page);
	std::vector<RE::GFxValue> args{ RE::GFxValue(static_cast<double>(focus)) };
	addPage(args, view.page);
	if (!call("_root.ShowPage", args)) {
		return false;
	}
	shownAt_ = std::chrono::steady_clock::now();
	testLogMenuPage(view, *uiMovie);
	page_ = std::move(view.page);
	change_ = view.change;
	return true;
}

std::size_t StatMenu::keptFocus(const Page& page) const
{
	return indexBelow(page.buttons.size(), uiMovie->GetVariableDouble("_root.focused")).value_or(0);
}

bool StatMenu::call(const char* function, const std::vector<RE::GFxValue>& args)
{
	if (uiMovie->Invoke(function, nullptr, args.data(), static_cast<std::uint32_t>(args.size()))) {
		return true;
	}
	SKSE::log::error("Stat menu: the call of {} in the movie failed", function);
	return false;
}

std::chrono::milliseconds StatMenu::shownFor() const
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - shownAt_);
}

void StatMenu::press(double number)
{
	const auto button = indexBelow(page_.buttons.size(), number);
	if (!button) {
		SKSE::log::warn("Stat menu: a press of button {} ignored, the page has {}", number, page_.buttons.size());
		return;
	}
	const bool spendsPoint = page_.buttons[*button].row.has_value();
	const auto pause = spendsPoint && opensPage(change_) ? kPressPauseNewStat : kPressPause;
	const auto shown = shownFor();
	if (shown < pause) {
		SKSE::log::info("Stat menu: a press of button {} ignored, {} ms after the page appeared (pause {} ms)", *button,
			shown.count(), pause.count());
		return;
	}
	answer(*button);
}

void StatMenu::answer(std::size_t button)
{
	if (closing_) {
		// The game loses the request while its queue is full (13631), and the menu
		// would stay open. A second one changes nothing: the menu is gone by then.
		close();
		return;
	}
	if (!callbacks_) {
		return;  // `pressed` runs, and can still show a view
	}
	testLogMenuAnswer(button, shownFor(), *uiMovie);
	const auto callbacks = std::exchange(callbacks_, std::nullopt);
	if (auto next = nextAfter(*callbacks, button)) {
		callbacks_ = std::move(next->callbacks);
		failed_ = !show(std::move(next->view));
		if (!failed_) {
			return;
		}
	}
	close();
}

void StatMenu::close()
{
	if (std::exchange(closing_, true)) {
		SKSE::log::info("Stat menu: a press while it closes; the game is asked again to close it");
	}
	if (!testLosesMenuHide()) {
		RE::UIMessageQueue::GetSingleton()->AddMessage(kStatMenuName, RE::UI_MESSAGE_TYPE::kHide, nullptr);
	}
}

// Takes the request for the menu, and returns whether the game must open it.
// Fails with the reason for the log.
std::expected<bool, std::string_view> take(Request request)
{
	if (request.view.page.cancelButton >= request.view.page.buttons.size()) {
		return std::unexpected("the page has no button for Escape");
	}
	if (request.view.all.empty()) {
		return std::unexpected("it has no pages to fit the panel to");
	}
	const std::scoped_lock lock(g_state.mutex);
	if (!g_state.registered) {
		return std::unexpected("it is not registered");
	}
	if (g_state.open && g_state.pressThread != REX::W32::GetCurrentThreadId()) {
		return std::unexpected("it is open already");
	}
	g_state.pressThread.reset();
	g_state.next = std::move(request);
	return !std::exchange(g_state.open, true);
}
}

std::expected<void, std::string> registerStatMenu(const AddressLookup& ids)
{
	if (auto known = ids.requireWithSink(kMenuIds); !known) {
		return known;
	}
	auto* const ui = RE::UI::GetSingleton();
	if (ui == nullptr || RE::UIMessageQueue::GetSingleton() == nullptr) {
		return std::unexpected("the game has no UI or no queue for its messages");
	}
	ui->Register(kStatMenuName, StatMenu::create);
	const std::scoped_lock lock(g_state.mutex);
	g_state.registered = true;
	return {};
}

bool showStatMenu(MenuView view, MenuCallbacks callbacks)
{
	const auto opens = take({ .view = std::move(view), .callbacks = std::move(callbacks) });
	if (!opens) {
		SKSE::log::warn("Stat menu: a view refused: {}", opens.error());
		return false;
	}
	if (*opens) {
		RE::UIMessageQueue::GetSingleton()->AddMessage(kStatMenuName, RE::UI_MESSAGE_TYPE::kShow, nullptr);
	}
	return true;
}

bool statMenuOpen()
{
	const std::scoped_lock lock(g_state.mutex);
	return g_state.open;
}
}
