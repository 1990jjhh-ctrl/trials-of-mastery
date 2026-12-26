#pragma once

// Telling apart the callers of code that a hook sits in (Stats plan, G6 and
// G7).

#include <optional>
#include <utility>

namespace tom::stats
{

// Marks a call the game is about to make on this thread, for a hook deeper in
// it that other callers reach too: only the hooked caller sets a mark.
//
// The hook takes the mark, which clears it, so that whatever the game calls
// after that inside the same call is not taken for the marked one. A scope
// puts the mark of the call around it back when it ends, however it ends and
// whether its mark was taken or not.
//
// Not thread-safe: keep one per thread.
template <class Mark>
class CallMark
{
public:
	// Marks one call, or with nullopt, one that must count as unmarked.
	class Scope
	{
	public:
		Scope(CallMark& call, std::optional<Mark> mark) :
			call_(call), outer_(std::exchange(call.mark_, mark)) {}
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
		~Scope() { call_.mark_ = outer_; }

	private:
		CallMark&           call_;
		std::optional<Mark> outer_;
	};

	// The mark of the call, which ends here; nullopt without one.
	[[nodiscard]] std::optional<Mark> take() { return std::exchange(mark_, std::nullopt); }

private:
	std::optional<Mark> mark_;
};

}
