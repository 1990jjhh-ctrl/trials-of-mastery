#pragma once

// The game-independent part of the level-up handling (ST-19; Stats plan, G5):
// which player level-ups share one stat box.

#include <cstdint>
#include <optional>
#include <vector>

namespace tom::stats
{

// The player's consecutive level-ups of one opening of the skills menu. When
// the XP covers several levels, the skills menu runs one level-up per menu
// update, each where the vanilla LevelUp menu would open. The stat box opens
// once, after the last of them, so they are collected here until none is
// pending. Not thread-safe: the caller locks.
class LevelUpBatch
{
public:
	// Records a level-up to `level`. When no other level-up is pending, the
	// batch is complete: returns its levels in the order recorded and starts
	// a new batch. Returns nullopt while another level-up is pending.
	[[nodiscard]] std::optional<std::vector<std::int32_t>> add(std::int32_t level, bool anotherPending);

	// Ends the batch without a last level-up, e.g. when the skills menu
	// closed while one was still counted as pending. Returns its levels, none
	// for an empty batch, and starts a new batch.
	[[nodiscard]] std::vector<std::int32_t> drop();

	[[nodiscard]] bool empty() const { return levels_.empty(); }

private:
	std::vector<std::int32_t> levels_;
};

}
