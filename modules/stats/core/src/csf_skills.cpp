#include "tom/stats/core/csf_skills.h"

#include "ascii_case.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>

namespace tom::stats
{

namespace
{

constexpr char kKeySeparator = ':';

// The path as UTF-8; see table_folder.cpp.
std::string utf8(const std::filesystem::path& path)
{
	const auto text = path.u8string();
	return { text.begin(), text.end() };
}

bool isSpace(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// The position after the whitespace and comments that start at `at`.
std::size_t skipBlank(std::string_view text, std::size_t at)
{
	while (at < text.size()) {
		if (isSpace(text[at])) {
			++at;
		} else if (text.substr(at, 2) == "//") {
			const auto end = text.find('\n', at);
			at = end == std::string_view::npos ? text.size() : end + 1;
		} else if (text.substr(at, 2) == "/*") {
			const auto end = text.find("*/", at + 2);
			at = end == std::string_view::npos ? text.size() : end + 2;
		} else {
			return at;
		}
	}
	return at;
}

// The position after the string that starts with the quote at `at`.
std::size_t skipString(std::string_view text, std::size_t at)
{
	for (++at; at < text.size(); ++at) {
		if (text[at] == '\\') {
			++at;
		} else if (text[at] == '"') {
			return at + 1;
		}
	}
	return text.size();
}

// Whether the character at `at` is a comma that only whitespace and comments
// separate from a closing bracket or brace.
bool isTrailingComma(std::string_view text, std::size_t at)
{
	if (text[at] != ',') {
		return false;
	}
	const auto next = skipBlank(text, at + 1);
	return next < text.size() && (text[next] == ']' || text[next] == '}');
}

// The text without the commas that only whitespace and comments separate
// from a closing bracket or brace, which nlohmann::json does not accept.
std::string withoutTrailingCommas(std::string_view text)
{
	std::string result;
	result.reserve(text.size());
	std::size_t at = 0;
	while (at < text.size()) {
		const char c = text[at];
		if (c == '"') {
			const auto end = skipString(text, at);
			result.append(text.substr(at, end - at));
			at = end;
			continue;
		}
		if (c == '/' && (text.substr(at, 2) == "//" || text.substr(at, 2) == "/*")) {
			const auto end = skipBlank(text, at);
			result.append(text.substr(at, end - at));
			at = end;
			continue;
		}
		if (!isTrailingComma(text, at)) {
			result.push_back(c);
		}
		++at;
	}
	return result;
}

std::optional<std::string> readText(const std::filesystem::path& file)
{
	std::ifstream stream(file, std::ios::binary);
	if (!stream) {
		return std::nullopt;
	}
	std::string text{ std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
	if (stream.bad()) {
		return std::nullopt;
	}
	return text;
}

bool isJsonFile(const std::filesystem::directory_entry& entry)
{
	std::error_code error;
	return entry.is_regular_file(error) && equalsIgnoreCase(utf8(entry.path().extension()), ".json");
}

void readConfig(CsfSkillKeys& keys, const std::filesystem::path& file)
{
	const auto name = utf8(file.filename());
	const auto text = readText(file);
	if (!text) {
		keys.fail(std::format("{}: cannot be read", name));
		return;
	}
	const auto ids = csfConfigSkillIds(*text);
	if (!ids) {
		keys.fail(std::format("{}: {}", name, ids.error()));
		return;
	}
	keys.add(utf8(file.stem()), *ids);
}

}

std::optional<std::string> csfSkillKey(std::string_view file, std::string_view skillId)
{
	const auto valid = [](std::string_view part) { return !part.empty() && !part.contains(kKeySeparator); };
	if (!valid(file) || !valid(skillId)) {
		return std::nullopt;
	}
	return std::format("{}{}{}", file, kKeySeparator, skillId);
}

std::expected<std::vector<std::string>, std::string> csfConfigSkillIds(std::string_view text)
{
	const auto config = nlohmann::json::parse(withoutTrailingCommas(text), nullptr, false, true);
	if (config.is_discarded()) {
		return std::unexpected("is not valid JSON");
	}
	if (!config.is_object() || !config.contains("skills") || !config["skills"].is_array()) {
		return std::unexpected("has no \"skills\" list");
	}
	std::vector<std::string> ids;
	for (const auto& skill : config["skills"]) {
		if (!skill.is_object() || !skill.contains("id") || !skill["id"].is_string()) {
			return std::unexpected(std::format("skill {} has no string \"id\"", ids.size()));
		}
		ids.push_back(skill["id"].get<std::string>());
	}
	return ids;
}

bool CsfSkillKeys::IgnoreCase::operator()(std::string_view a, std::string_view b) const
{
	return lessIgnoreCase(a, b);
}

std::size_t CsfSkillKeys::size() const
{
	return static_cast<std::size_t>(std::ranges::count_if(keys_, [](const auto& entry) { return entry.second.has_value(); }));
}

std::optional<std::string> CsfSkillKeys::find(std::string_view skillId) const
{
	const auto found = keys_.find(skillId);
	return found != keys_.end() ? found->second : std::nullopt;
}

void CsfSkillKeys::add(std::string_view file, const std::vector<std::string>& skillIds)
{
	for (const auto& id : skillIds) {
		auto key = csfSkillKey(file, id);
		if (!key) {
			fail(std::format("{}: skill \"{}\" gives no key \"<file>:<skill ID>\"", file, id));
			continue;
		}
		const auto [entry, added] = keys_.try_emplace(id, key);
		if (added || entry->second == key) {
			continue;
		}
		if (entry->second) {
			fail(std::format("skill \"{}\" is defined as {} and as {}; it gets no key", id, *entry->second, *key));
		} else {
			fail(std::format("skill \"{}\" is defined once more as {}; it gets no key", id, *key));
		}
		entry->second = std::nullopt;
	}
}

CsfSkillKeys readCsfSkillKeys(const std::filesystem::path& folder)
{
	CsfSkillKeys    keys;
	std::error_code error;
	if (!std::filesystem::exists(folder, error)) {
		return keys;
	}
	std::vector<std::filesystem::path> files;
	for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
		if (isJsonFile(*it)) {
			files.push_back(it->path());
		}
	}
	if (error) {
		keys.fail(std::format("{}: cannot be read ({})", utf8(folder), error.message()));
	}
	// In name order, so the problems come out the same on every run.
	std::ranges::sort(files);
	for (const auto& file : files) {
		readConfig(keys, file);
	}
	return keys;
}

}
