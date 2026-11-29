// What the game layer applies to the actors' permanent modifiers across a
// session, a save and a load (Stats plan, G3). The game is modelled by the
// permanent modifiers it holds: they get every AvDelta the game layer
// applies, are saved with the game and come back with a load. Applying every
// AvDelta the service returns, and nothing else, keeps them equal to the
// stored contributions, so nothing the save holds is applied twice (ST-10).
#include "stats_service_fixture.h"

#include "tom/stats/core/actor_lifecycle.h"
#include "tom/stats/core/config/settings.h"
#include "tom/stats/core/config/tables.h"
#include "tom/stats/core/curve.h"
#include "tom/stats/core/effects.h"
#include "tom/stats/core/kept_record.h"
#include "tom/stats/core/persistence.h"
#include "tom/stats/core/stats_service.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using tom::stats::ActorIdResolver;
using tom::stats::ActorRaces;
using tom::stats::AvDeltasByActor;
using tom::stats::Bytes;
using tom::stats::deserialize;
using tom::stats::ensureActor;
using tom::stats::KeptRecord;
using tom::stats::kStatsRecordVersion;
using tom::stats::LinearCurve;
using tom::stats::newerThanThisBuild;
using tom::stats::renewAfterLoad;
using tom::stats::restore;
using tom::stats::SaveRecord;
using tom::stats::serialize;
using tom::stats::Settings;
using tom::stats::StatsService;
using tom::stats::Tables;

using namespace service_test;

namespace
{
class SameIds final : public ActorIdResolver
{
public:
	std::optional<ActorId> resolve(ActorId saved) override { return saved; }
};

// An amount per actor value name.
using Amounts = std::map<std::string, double>;

// The permanent modifier of each actor value per actor, as the game holds it.
using Modifiers = std::map<ActorId, Amounts>;

void applyToGame(Modifiers& game, const AvDeltasByActor& deltas)
{
	for (const auto& [actor, changes] : deltas) {
		for (const auto& change : changes) {
			game[actor][change.actorValue] += change.delta;
		}
	}
}

void applyToGame(Modifiers& game, ActorId actor, const std::vector<tom::stats::AvDelta>& deltas)
{
	applyToGame(game, AvDeltasByActor{ { actor, deltas } });
}

// applyToGame() as the game layer does it while a STAT record is kept: not at all.
void applyUnlessKept(Modifiers& game, const KeptRecord& kept, const AvDeltasByActor& deltas)
{
	if (!kept.holdsRecord()) {
		applyToGame(game, deltas);
	}
}

double amountOf(const Amounts& amounts, const std::string& actorValue)
{
	const auto amount = amounts.find(actorValue);
	return amount != amounts.end() ? amount->second : 0.0;
}

// The actor values whose amounts differ between the game and the service,
// where a missing one counts as 0.
std::vector<std::string> mismatches(const Amounts& held, const Amounts& stored)
{
	std::set<std::string> actorValues;
	for (const auto& [actorValue, amount] : held) {
		actorValues.insert(actorValue);
	}
	for (const auto& [actorValue, amount] : stored) {
		actorValues.insert(actorValue);
	}
	std::vector<std::string> result;
	for (const auto& actorValue : actorValues) {
		const double game = amountOf(held, actorValue);
		const double service = amountOf(stored, actorValue);
		if (std::abs(game - service) > 1e-9) {
			result.push_back(std::format("{}: game {}, stored {}", actorValue, game, service));
		}
	}
	return result;
}

// The mismatches of each actor the service knows.
std::map<ActorId, std::vector<std::string>> outOfSync(const Modifiers& game, const StatsService& service)
{
	std::map<ActorId, std::vector<std::string>> result;
	for (const ActorId actor : service.actorIds()) {
		const Amounts held = game.contains(actor) ? game.at(actor) : Amounts{};
		auto          differ = mismatches(held, service.actorSnapshot(actor).value().ledger.contributions);
		if (!differ.empty()) {
			result.emplace(actor, std::move(differ));
		}
	}
	return result;
}

// Every actor value that either the game or the service has for an actor
// holds the same amount in both.
void checkInSync(const Modifiers& game, const StatsService& service)
{
	CHECK(outOfSync(game, service).empty());
}

// A save: the game's modifiers and the co-save's bytes.
struct Save
{
	Modifiers game;
	Bytes     coSave;
};

Save saveGame(const Modifiers& game, const StatsService& service)
{
	return Save{ .game = game, .coSave = serialize(service) };
}

// A load as the game layer does it: the game puts its modifiers back, the
// co-save restores the service, then the races are renewed. The AvDeltas of
// both service steps are applied once the game has loaded (kPostLoadGame).
void loadGame(const Save& saved, Modifiers& game, StatsService& service, const ActorRaces& races)
{
	game = saved.game;
	SameIds resolver;
	auto    state = deserialize(saved.coSave, resolver);
	REQUIRE(state);
	applyToGame(game, restore(service, std::move(*state)).deltas);
	applyToGame(game, renewAfterLoad(service, races));
}

// A Nord player with a raised CON, as the session before the save leaves it.
StatsService playedSession(Modifiers& game)
{
	StatsService stats = service();
	applyToGame(game, kPlayer, ensureActor(stats, kPlayer, "NordRace"));
	applyToGame(game, kPlayer, *stats.setModifier(kPlayer, kCon, "Mod:Test", 4));
	return stats;
}
}

TEST_CASE("applying every AvDelta keeps the permanent modifiers at the stored contributions",
	"[av_application]")
{
	Modifiers    game;
	StatsService stats = playedSession(game);
	checkInSync(game, stats);
	CHECK_THAT(game[kPlayer]["Health"], WithinAbs(above(kHealthCurve, 6.0), 1e-9));

	applyToGame(game, kPlayer, *stats.setRace(kPlayer, "BretonRace"));
	checkInSync(game, stats);
	applyToGame(game, kPlayer, *stats.setRace(kPlayer, "NordRace"));
	checkInSync(game, stats);
	CHECK_THAT(game[kPlayer]["Health"], WithinAbs(above(kHealthCurve, 6.0), 1e-9));
}

TEST_CASE("a load applies nothing that the save holds", "[av_application][save]")
{
	Modifiers    game;
	StatsService stats = playedSession(game);
	const Save   saved = saveGame(game, stats);
	// A change after the save, which the load drops with the game's state.
	applyToGame(game, kPlayer, *stats.setModifier(kPlayer, kCon, "Mod:Test", 8));

	loadGame(saved, game, stats, { { kPlayer, "NordRace" } });

	CHECK(game == saved.game);
	checkInSync(game, stats);
	// A second load of the same save, and a save of the loaded game, too.
	loadGame(saveGame(game, stats), game, stats, { { kPlayer, "NordRace" } });
	CHECK(game == saved.game);
	checkInSync(game, stats);
}

TEST_CASE("a load applies only what a patch changed since the save", "[av_application][save][race]")
{
	Modifiers  game;
	const Save saved = saveGame(game, playedSession(game));
	// The next session's tables raise the Nord adjustment of CON from +2 to +3.
	Tables patched = tables();
	patched.stats[kCon].raceAdjustments["NordRace"] = 3;
	StatsService stats(Settings{}, patched, kPlayer);

	loadGame(saved, game, stats, { { kPlayer, "NordRace" } });

	checkInSync(game, stats);
	// CON 7 above the default base: +3 from the race and +4 from the modifier.
	CHECK_THAT(game[kPlayer]["Health"], WithinAbs(above(kHealthCurve, 7.0), 1e-9));
}

TEST_CASE("a load applies a changed default base without moving the pools", "[av_application][save][base]")
{
	Modifiers  game;
	const Save saved = saveGame(game, playedSession(game));
	Tables     patched = tables();
	patched.stats[kCon].defaultBase = 12;
	StatsService stats(Settings{}, patched, kPlayer);

	loadGame(saved, game, stats, { { kPlayer, "NordRace" } });

	CHECK(game == saved.game);
	checkInSync(game, stats);
}

TEST_CASE("a load applies the restore's AvDeltas of a patched effect curve", "[av_application][save][restore]")
{
	Modifiers  game;
	const Save saved = saveGame(game, playedSession(game));
	// The next session's tables give CON a steeper Health curve.
	Tables                patched = tables();
	constexpr LinearCurve steeper{ .a = 7.0, .b = 3.0 };
	patched.stats[kCon].effects["Health"].curve = steeper;
	StatsService stats(Settings{}, patched, kPlayer);

	SameIds resolver;
	auto    state = deserialize(saved.coSave, resolver);
	REQUIRE(state);
	// restore() itself reports the change to the saved contribution, so the
	// game layer applies its AvDeltas like those of the steps after it.
	CHECK_FALSE(restore(stats, std::move(*state)).deltas.empty());

	loadGame(saved, game, stats, { { kPlayer, "NordRace" } });

	checkInSync(game, stats);
	CHECK_THAT(game[kPlayer]["Health"], WithinAbs(above(steeper, 6.0), 1e-9));
}

TEST_CASE("a load of a save without stats applies the race adjustments once", "[av_application][save]")
{
	// A save made without the plugin: the game holds none of its modifiers,
	// and the co-save has no record, so nothing is restored.
	Modifiers    game;
	StatsService stats = service();

	applyToGame(game, renewAfterLoad(stats, { { kPlayer, "NordRace" } }));
	checkInSync(game, stats);
	applyToGame(game, renewAfterLoad(stats, { { kPlayer, "NordRace" } }));

	checkInSync(game, stats);
	CHECK_THAT(game[kPlayer]["Health"], WithinAbs(above(kHealthCurve, 2.0), 1e-9));
}

TEST_CASE("while a newer save's STAT record is kept, no AvDelta changes the game", "[av_application][kept_record]")
{
	// A newer build saved the game with its own contributions.
	Modifiers    game;
	StatsService newer = playedSession(game);
	const Save   saved = saveGame(game, newer);
	// This build keeps the record unread, so its service has no actors, and
	// the load adds the player with its race's adjustments.
	game = saved.game;
	KeptRecord kept;
	kept.keep(SaveRecord{ .version = kStatsRecordVersion + 1, .bytes = saved.coSave });
	REQUIRE(newerThanThisBuild(*kept.current()));
	StatsService    stats = service();
	AvDeltasByActor deltas = renewAfterLoad(stats, { { kPlayer, "NordRace" } });
	REQUIRE_FALSE(deltas.empty());
	// A change later in the session.
	const auto raised = stats.setModifier(kPlayer, kCon, "Mod:Test", 8);
	REQUIRE(raised);
	deltas[kPlayer].insert(deltas[kPlayer].end(), raised->begin(), raised->end());

	Modifiers ungated = game;
	applyToGame(ungated, deltas);
	applyUnlessKept(game, kept, deltas);

	CHECK(game == saved.game);
	// The save writes the kept record back with the game's modifiers, which
	// the newer build then finds at its contributions; applied, the AvDeltas
	// would have moved them apart.
	StatsService reloaded = service();
	SameIds      resolver;
	auto         state = deserialize(kept.current()->bytes, resolver);
	REQUIRE(state);
	REQUIRE(restore(reloaded, std::move(*state)).deltas.empty());
	checkInSync(game, reloaded);
	CHECK_FALSE(outOfSync(ungated, reloaded).empty());
}
