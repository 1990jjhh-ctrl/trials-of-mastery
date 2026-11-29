#pragma once

// The keys of Custom Skills Framework (CSF) skills in the skills table
// (ST-16, §7.8 of docs/stats/PRD.md; Stats plan, assumption 9 and G4): a CSF
// skill is named "<file>:<skill ID>", with <file> the name of the CSF config
// file that defines it, without the extension, e.g.
// "skyrimacrobatics:acrobatics". G4 and G6 build every CSF skill key here.
//
// CSF 3.2.0 reads its skill configs from the .json files in
// Data/SKSE/Plugins/CustomSkills (its log and its strings). It also reads
// legacy configs from Data/NetScriptFramework/Plugins, whose skills this does
// not name.

#include <cstddef>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tom::stats
{

// "<file>:<skill ID>". Nullopt when either part is empty or holds a ':', as
// the key would not be a namespaced name (ST-27).
[[nodiscard]] std::optional<std::string> csfSkillKey(std::string_view file, std::string_view skillId);

// The skill IDs a CSF config defines: the "id" of each entry of its "skills"
// list, in order. Comments and trailing commas are accepted, as CSF's own
// JSON reader accepts them (the shipped config of skyrim-acrobatics-ng has a
// trailing comma). Fails, with the reason, for text that is not JSON, has no
// "skills" list, or has an entry without a string "id".
[[nodiscard]] std::expected<std::vector<std::string>, std::string> csfConfigSkillIds(std::string_view text);

// The keys of the skills that the CSF configs in one folder define.
class CsfSkillKeys
{
public:
	// The key of the skill ID, which is compared without ASCII case, or
	// nullopt for an ID no config defines, or two configs do.
	[[nodiscard]] std::optional<std::string> find(std::string_view skillId) const;

	// Adds the skills one config defines. A skill ID another config also
	// defines, or one that gives no valid key, gets no key, and the problem
	// is recorded.
	void add(std::string_view file, const std::vector<std::string>& skillIds);

	// Notes a config that could not be read.
	void fail(std::string problem) { problems_.push_back(std::move(problem)); }

	// The number of skill IDs with a key.
	[[nodiscard]] std::size_t                     size() const;
	[[nodiscard]] const std::vector<std::string>& problems() const { return problems_; }

private:
	struct IgnoreCase
	{
		using is_transparent = void;
		bool operator()(std::string_view a, std::string_view b) const;
	};

	// Nullopt for an ID that two configs define.
	std::map<std::string, std::optional<std::string>, IgnoreCase> keys_;
	std::vector<std::string>                                      problems_;
};

// Reads the .json files directly in `folder` with csfConfigSkillIds(); each
// file's name without the extension is the <file> of its skills' keys. A
// missing folder gives no keys and no problem; a file that cannot be read or
// is not a CSF config is a problem, and its skills get no key.
[[nodiscard]] CsfSkillKeys readCsfSkillKeys(const std::filesystem::path& folder);

}
