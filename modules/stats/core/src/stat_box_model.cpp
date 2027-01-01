#include "tom/stats/core/stat_box_model.h"

#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/stat_box_format.h"
#include "tom/stats/core/stat_value.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tom::stats
{

namespace
{
// The button texts that ST-21 and ST-24 name.
constexpr std::string_view kOk = "OK";
constexpr std::string_view kLevelUp = "Level Up";
constexpr std::string_view kCancel = "Cancel";
constexpr std::string_view kBack = "Back";
constexpr std::string_view kNext = "Next";

// A group name and one line, so a page shows at least one line of a section.
constexpr std::size_t kMinLinesPerPage = 2;
// The most buttons an overview page needs: "Level Up", "Next", "Back" and
// "Cancel". It leaves a paged list room for "Back", "Next" and two items.
constexpr std::size_t kMinButtons = 4;

// The stat box shows whole numbers (ST-24; Stats plan, assumption 17).
[[nodiscard]] std::string valueText(double value)
{
	return formatStatNumber(value, Rounding::Down);
}

// The cost rounded up, but not by more than addXp's tolerance, so the XP
// never shows as having reached a cost it has not paid, and a cost it pays
// shows as the whole number it is.
[[nodiscard]] std::string costText(double cost)
{
	return formatStatNumber(cost * (1.0 - kCostTolerance), Rounding::Up);
}

// The name without its namespace ("LUC" for "Luck:LUC").
[[nodiscard]] std::string_view withoutNamespace(std::string_view name)
{
	const std::string_view space = namespaceOf(name);
	return space.empty() ? name : name.substr(space.size() + 1);
}

void appendOnce(std::vector<std::string>& groups, const std::string& group)
{
	if (std::ranges::find(groups, group) == groups.end()) {
		groups.push_back(group);
	}
}

// Calls the provider of the group's section. It gets a copy, so a provider
// that removes itself from the registry does no harm.
[[nodiscard]] std::expected<std::vector<std::string>, Error> provideLines(SectionProvider provider, std::string_view group)
{
	try {
		return provider();
	} catch (const std::exception& error) {
		return std::unexpected(Error{ std::format("the stat box section provider of {} failed: {}", group, error.what()) });
	} catch (...) {
		return std::unexpected(Error{ std::format("the stat box section provider of {} failed", group) });
	}
}

[[nodiscard]] TextLine freePointsLine(std::int32_t points)
{
	return TextLine{ .name = "Free points", .rest = std::format(": {}", points) };
}

// A line that loses its end when it is too wide.
[[nodiscard]] TextLine nameOnly(std::string_view text)
{
	return TextLine{ .name = std::string(text), .rest = {} };
}

[[nodiscard]] std::string joined(const TextLine& line)
{
	return line.name + line.rest;
}

// The number of parts of at most perPart items each that n items need.
[[nodiscard]] std::size_t partCount(std::size_t n, std::size_t perPart)
{
	return (n + perPart - 1) / perPart;
}

// The items of one part when n items are spread evenly over parts parts: the
// first n mod parts of them get one item more (Stats plan, assumption 17).
struct Part
{
	std::size_t first = 0;
	std::size_t size = 0;
};

[[nodiscard]] Part part(std::size_t n, std::size_t parts, std::size_t index)
{
	const std::size_t size = n / parts;
	const std::size_t longer = n % parts;
	return Part{ .first = index * size + std::min(index, longer), .size = size + (index < longer ? 1U : 0U) };
}

// "<title> (<i> / <k>)" for the part with that index of count parts.
[[nodiscard]] std::string partTitle(std::string_view title, std::size_t index, std::size_t count)
{
	return std::format("{} ({} / {})", title, index + 1, count);
}

// Fills the overview pages with the sections in order (ST-24; Stats plan,
// assumption 17). Every line counts toward the lines per page, the group
// names and the empty lines between sections included.
class OverviewPages
{
public:
	explicit OverviewPages(std::size_t linesPerPage) :
		linesPerPage_(linesPerPage)
	{}

	// Adds the section to the current page, or starts a new page when it does
	// not fit there. A section longer than a page gets pages of its own.
	void add(std::string_view group, const std::vector<TextLine>& lines)
	{
		if (lines.size() + 1 > linesPerPage_) {
			endPage();
			split(group, lines);
			return;
		}
		if (!current_.empty() && current_.size() + 1 + lines.size() + 1 > linesPerPage_) {
			endPage();
		}
		if (!current_.empty()) {
			current_.emplace_back();
		}
		current_.push_back(nameOnly(group));
		current_.insert(current_.end(), lines.begin(), lines.end());
	}

	// The lines of each page, once the last section is added; one empty page
	// without sections.
	[[nodiscard]] std::vector<std::vector<TextLine>> pages()
	{
		endPage();
		if (pages_.empty()) {
			pages_.emplace_back();
		}
		return std::move(pages_);
	}

private:
	// The section's lines spread evenly over as few pages as hold them under
	// the group name and its part.
	void split(std::string_view group, const std::vector<TextLine>& lines)
	{
		const std::size_t count = partCount(lines.size(), linesPerPage_ - 1);
		for (std::size_t index = 0; index < count; ++index) {
			const Part shown = part(lines.size(), count, index);
			current_.push_back(nameOnly(partTitle(group, index, count)));
			const auto first = lines.begin() + static_cast<std::ptrdiff_t>(shown.first);
			current_.insert(current_.end(), first, first + static_cast<std::ptrdiff_t>(shown.size));
			endPage();
		}
	}

	void endPage()
	{
		if (current_.empty()) {
			return;
		}
		pages_.push_back(std::move(current_));
		current_.clear();
	}

	std::size_t                        linesPerPage_;
	std::vector<TextLine>              current_;  // the lines of the page being filled
	std::vector<std::vector<TextLine>> pages_;
};
}

std::string messageText(const Page& page)
{
	std::string text;
	if (!page.heading.empty()) {
		text = page.heading + '\n';
	}
	for (const TextLine& line : page.lines) {
		text += joined(line);
		text += '\n';
	}
	if (!page.lines.empty()) {
		text.pop_back();
	}
	return text;
}

StatBoxModel::StatBoxModel(StatsService& service, const Tables& tables, const StatBoxSections& sections,
	StatBoxLayout layout) :
	service_(service),
	tables_(tables),
	layout_{ .maxButtons = std::max(layout.maxButtons, kMinButtons), .linesPerPage = std::max(layout.linesPerPage, kMinLinesPerPage) }
{
	const std::vector<StatId>      stats = service_.registry().activeStats();
	const std::vector<std::string> groups = groupsOf(stats);
	for (const std::string& group : groups) {
		const SectionProvider* provider = sections.find(group);
		if (provider == nullptr) {
			continue;
		}
		auto lines = provideLines(*provider, group);
		if (!lines) {
			errors_.push_back(std::move(lines.error()));
			continue;
		}
		providedLines_.emplace(group, std::move(*lines));
	}
}

Page StatBoxModel::page() const
{
	return view().page;
}

std::vector<Page> StatBoxModel::pages() const
{
	std::vector<Page> result;
	for (View& view : views()) {
		result.push_back(std::move(view.page));
	}
	return result;
}

PressResult StatBoxModel::press(std::size_t button)
{
	View current = view();
	if (button >= current.actions.size()) {
		return PressResult{ .next = std::move(current.page), .change = PageChange::Unchanged, .deltas = {}, .error = Error{ std::format("the page has no button {}", button) } };
	}
	const Action action = std::move(current.actions[button]);
	if (std::holds_alternative<Close>(action)) {
		startOver();
		return PressResult{ .next = Closed{}, .change = PageChange::Unchanged, .deltas = {}, .error = std::nullopt };
	}
	if (const auto* open = std::get_if<Open>(&action)) {
		// The screen shown, which is the overview when the points of a list are
		// gone (screen()).
		const PageChange change = open->screen == screen() ? PageChange::Turned : PageChange::Opened;
		show(*open);
		return PressResult{ .next = page(), .change = change, .deltas = {}, .error = std::nullopt };
	}
	auto deltas = service_.assignFreePoint(std::get<Assign>(action).stat);
	if (!deltas) {
		return PressResult{ .next = page(), .change = PageChange::Unchanged, .deltas = {}, .error = std::move(deltas.error()) };
	}
	PageChange change = PageChange::PointSpent;
	if (!canAssign()) {
		// After the last point the box starts over on its first page (ST-21),
		// also when points become pending again while it is open.
		startOver();
		change = PageChange::Opened;
	}
	return PressResult{ .next = page(), .change = change, .deltas = std::move(*deltas), .error = std::nullopt };
}

PressResult StatBoxModel::press(std::size_t button, const Page& shown)
{
	Page current = page();
	if (current != shown) {
		return PressResult{ .next = std::move(current), .change = PageChange::Opened, .deltas = {}, .error = Error{ "the page changed while the box showed it" } };
	}
	return press(button);
}

bool StatBoxModel::canAssign() const
{
	return service_.pendingPoints() > 0 && !service_.pointAssignmentClaimed();
}

StatBoxModel::Screen StatBoxModel::screen() const
{
	return canAssign() ? screen_ : Screen::Stats;
}

StatBoxModel::View StatBoxModel::view() const
{
	std::vector<View> all = views();
	return std::move(all[std::min(pageOf(screen()), all.size() - 1)]);
}

std::vector<StatBoxModel::View> StatBoxModel::views() const
{
	switch (screen()) {
	case Screen::LevelUp:
		return levelUpViews();
	case Screen::Group:
		return groupViews();
	case Screen::Stats:
		break;
	}
	return statsViews();
}

std::vector<StatBoxModel::View> StatBoxModel::statsViews() const
{
	std::vector<std::vector<TextLine>> pages = overviewLines();
	const bool                         levelUp = canAssign();
	std::vector<View>                  result(pages.size());
	for (std::size_t index = 0; index < pages.size(); ++index) {
		View& view = result[index];
		if (pages.size() > 1) {
			view.page.heading = std::format("Page {} / {}", index + 1, pages.size());
		}
		view.page.lines = std::move(pages[index]);
		if (levelUp) {
			view.add(kLevelUp, Open{ .screen = Screen::LevelUp, .group = {}, .page = 0 });
		}
		if (index + 1 < pages.size()) {
			view.add(kNext, Open{ .screen = Screen::Stats, .group = {}, .page = index + 1 });
		}
		if (index > 0) {
			view.add(kBack, Open{ .screen = Screen::Stats, .group = {}, .page = index - 1 });
		}
		view.page.cancelButton = view.actions.size();
		view.add(levelUp ? kCancel : kOk, Close{});
	}
	return result;
}

std::vector<StatBoxModel::View> StatBoxModel::levelUpViews() const
{
	std::vector<StatId> stats = assignableStats();
	if (stats.size() + 1 > layout_.maxButtons) {
		return groupsViews(stats);
	}
	return listViews(statItems(std::move(stats)), Open{ .screen = Screen::Stats, .group = {}, .page = overviewPage_ },
		kLevelUp, {});
}

std::vector<StatBoxModel::View> StatBoxModel::groupsViews(const std::vector<StatId>& stats) const
{
	View items;
	for (const std::string& group : groupsOf(stats)) {
		items.add(group, Open{ .screen = Screen::Group, .group = group, .page = 0 });
	}
	return listViews(std::move(items), Open{ .screen = Screen::Stats, .group = {}, .page = overviewPage_ }, kLevelUp,
		{});
}

std::vector<StatBoxModel::View> StatBoxModel::groupViews() const
{
	std::vector<StatId> stats = assignableStats();
	std::erase_if(stats, [this](const StatId& stat) { return groupOf(stat) != group_; });
	return listViews(statItems(std::move(stats)), Open{ .screen = Screen::LevelUp, .group = {}, .page = levelUpPage_ },
		group_, group_);
}

StatBoxModel::View StatBoxModel::statItems(std::vector<StatId> stats) const
{
	View result;
	for (StatId& stat : stats) {
		Button button = statButton(stat);
		result.add(std::move(button), Assign{ std::move(stat) });
	}
	return result;
}

std::vector<StatBoxModel::View> StatBoxModel::listViews(View items, const Open& back, std::string_view title,
	std::string_view unpagedTitle) const
{
	// Paged, "Back" and "Next" leave the rest of the box to the items.
	const std::size_t n = items.actions.size();
	const std::size_t count = n + 1 > layout_.maxButtons ? partCount(n, layout_.maxButtons - 2) : 1;

	std::vector<View> result(count);
	for (std::size_t index = 0; index < count; ++index) {
		View& view = result[index];
		view.page.layout = PageLayout::List;
		view.page.heading = count > 1 ? partTitle(title, index, count) : std::string(unpagedTitle);
		view.page.lines = { freePointsLine(service_.pendingPoints()) };
		const Part shown = part(n, count, index);
		for (std::size_t item = shown.first; item < shown.first + shown.size; ++item) {
			view.add(std::move(items.page.buttons[item]), std::move(items.actions[item]));
		}
		if (index + 1 < count) {
			view.add(kNext, Open{ .screen = screen_, .group = group_, .page = index + 1 });
		}
		view.page.cancelButton = view.actions.size();
		view.add(kBack, index > 0 ? Open{ .screen = screen_, .group = group_, .page = index - 1 } : back);
	}
	return result;
}

std::vector<StatId> StatBoxModel::assignableStats() const
{
	std::vector<StatId> result = service_.registry().activeStats();
	std::erase_if(result, [this](const StatId& stat) { return !service_.registry().getsFreePoints(stat); });
	return result;
}

std::vector<std::vector<TextLine>> StatBoxModel::overviewLines() const
{
	const std::vector<StatId> stats = service_.registry().activeStats();
	OverviewPages             pages(layout_.linesPerPage);
	for (const std::string& group : groupsOf(stats)) {
		pages.add(group, sectionLines(group, stats));
	}
	return pages.pages();
}

std::vector<TextLine> StatBoxModel::sectionLines(const std::string& group, const std::vector<StatId>& stats) const
{
	std::vector<TextLine> lines;
	if (const auto provided = providedLines_.find(group); provided != providedLines_.end()) {
		for (const std::string& line : provided->second) {
			lines.push_back(nameOnly(line));
		}
		return lines;
	}
	const double r = service_.r();
	for (const StatId& stat : stats) {
		const auto reading = service_.read(service_.player(), stat);
		if (!reading || groupOf(stat) != group) {
			continue;
		}
		TextLine line = label(stat);
		line.rest += std::format(" {} ({} / {} XP)", valueText(reading->effective), valueText(reading->xp),
			costText(cost(r, reading->active)));
		lines.push_back(std::move(line));
	}
	return lines;
}

std::string StatBoxModel::shortName(const StatId& stat) const
{
	std::string fallback(withoutNamespace(stat.name));
	const auto  it = tables_.stats.find(stat);
	return it != tables_.stats.end() ? it->second.shortName.value_or(std::move(fallback)) : fallback;
}

std::optional<std::string> StatBoxModel::displayName(const StatId& stat) const
{
	const auto it = tables_.stats.find(stat);
	return it != tables_.stats.end() ? it->second.displayName : std::nullopt;
}

TextLine StatBoxModel::label(const StatId& stat) const
{
	const auto name = displayName(stat);
	if (!name) {
		return nameOnly(shortName(stat));
	}
	return TextLine{ .name = *name, .rest = std::format(" ({})", shortName(stat)) };
}

Button StatBoxModel::statButton(const StatId& stat) const
{
	const auto name = displayName(stat);
	const auto reading = service_.read(service_.player(), stat);
	if (!reading) {
		return Button{ .text = joined(label(stat)), .row = StatRow{ .button = shortName(stat), .detail = nameOnly(name.value_or("")) } };
	}
	const std::string value = valueText(reading->effective);
	return Button{ .text = std::format("{} {}", joined(label(stat)), value),
		.row = StatRow{ .button = shortName(stat),
			.detail = TextLine{ .name = name.value_or(""), .rest = name ? ": " + value : value } } };
}

std::string StatBoxModel::groupOf(const StatId& stat) const
{
	const auto it = tables_.stats.find(stat);
	if (it != tables_.stats.end()) {
		return it->second.group;
	}
	const std::string_view space = namespaceOf(stat.name);
	return std::string(space.empty() ? kOtherGroup : space);
}

std::vector<std::string> StatBoxModel::groupsOf(const std::vector<StatId>& stats) const
{
	std::vector<std::string> present;
	for (const StatId& stat : stats) {
		appendOnce(present, groupOf(stat));
	}
	// The stats files' groups, then the others by their first active stat, so
	// the namespace groups follow their registration (ST-21).
	std::vector<std::string> order = tables_.statGroups;
	for (const StatId& stat : service_.registry().activeStats()) {
		appendOnce(order, groupOf(stat));
	}
	std::vector<std::string> result;
	for (std::string& group : order) {
		if (group != kOtherGroup && std::ranges::find(present, group) != present.end()) {
			result.push_back(std::move(group));
		}
	}
	// Other gathers what fits nowhere else, so it comes last.
	if (std::ranges::find(present, kOtherGroup) != present.end()) {
		result.emplace_back(kOtherGroup);
	}
	return result;
}

std::size_t StatBoxModel::pageOf(Screen screen) const
{
	switch (screen) {
	case Screen::LevelUp:
		return levelUpPage_;
	case Screen::Group:
		return groupPage_;
	case Screen::Stats:
		break;
	}
	return overviewPage_;
}

void StatBoxModel::show(const Open& open)
{
	screen_ = open.screen;
	group_ = open.group;
	switch (open.screen) {
	case Screen::LevelUp:
		levelUpPage_ = open.page;
		return;
	case Screen::Group:
		groupPage_ = open.page;
		return;
	case Screen::Stats:
		overviewPage_ = open.page;
		return;
	}
}

void StatBoxModel::startOver()
{
	screen_ = Screen::Stats;
	overviewPage_ = 0;
	levelUpPage_ = 0;
	groupPage_ = 0;
}

}
