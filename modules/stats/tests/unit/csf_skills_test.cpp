// The keys of Custom Skills Framework skills (Stats plan, assumption 9, G4).
#include "tom/stats/core/csf_skills.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <vector>

using tom::stats::csfConfigSkillIds;
using tom::stats::csfSkillKey;
using tom::stats::CsfSkillKeys;
using tom::stats::readCsfSkillKeys;

namespace
{
using Ids = std::vector<std::string>;

// A fresh folder under the system temp directory, removed again at the end.
class TempFolder
{
public:
	TempFolder() :
		path_(std::filesystem::temp_directory_path() / ("tom-csf-skills-" + std::to_string(std::random_device{}())))
	{
		std::filesystem::create_directories(path_);
	}
	TempFolder(const TempFolder&) = delete;
	TempFolder& operator=(const TempFolder&) = delete;
	~TempFolder() { std::filesystem::remove_all(path_); }

	[[nodiscard]] const std::filesystem::path& path() const { return path_; }

	void write(const std::filesystem::path& relative, const std::string& text) const
	{
		std::filesystem::create_directories((path_ / relative).parent_path());
		std::ofstream(path_ / relative) << text;
	}

private:
	std::filesystem::path path_;
};

std::string config(const std::string& skills)
{
	return R"({ "version": 1, "showMenu": "a.esp|D62", "skills": [ )" + skills + " ] }";
}
}

TEST_CASE("a CSF skill key is its config file's name and its skill ID", "[csf_skills]")
{
	CHECK(csfSkillKey("skyrimacrobatics", "acrobatics") == "skyrimacrobatics:acrobatics");
	CHECK(csfSkillKey("My Skills", "Fishing") == "My Skills:Fishing");
}

TEST_CASE("a CSF skill key needs both parts without a colon", "[csf_skills]")
{
	CHECK(csfSkillKey("", "acrobatics") == std::nullopt);
	CHECK(csfSkillKey("skyrimacrobatics", "") == std::nullopt);
	CHECK(csfSkillKey("a:b", "acrobatics") == std::nullopt);
	CHECK(csfSkillKey("skyrimacrobatics", "x:y") == std::nullopt);
}

TEST_CASE("a CSF config gives the IDs of its skills in order", "[csf_skills]")
{
	CHECK(csfConfigSkillIds(config(R"({ "id": "acrobatics", "name": "Acrobatics" }, { "id": "climbing" })")) ==
		  Ids{ "acrobatics", "climbing" });
	CHECK(csfConfigSkillIds(config("")) == Ids{});
}

TEST_CASE("a CSF config may have comments and trailing commas, as CSF accepts them", "[csf_skills]")
{
	// As in skyrim-acrobatics-ng's skyrimacrobatics.json: a comma after the
	// last node of a list, and lines indented with tabs.
	const std::string text = R"({
	// The skills.
	"skills": [
		{ "id": "acrobatics", "nodes": [ { "id": "perk01", "links": [ "perk03", ], }, ] /* last */ },
	],
	"name": "a, ] }",
})";
	CHECK(csfConfigSkillIds(text) == Ids{ "acrobatics" });
}

TEST_CASE("a comma inside a string stays as it is", "[csf_skills]")
{
	CHECK(csfConfigSkillIds(config(R"({ "id": "a,]" })")) == Ids{ "a,]" });
	CHECK(csfConfigSkillIds(config(R"({ "id": "a\",}" })")) == Ids{ "a\",}" });
}

TEST_CASE("text that is no CSF config fails with the reason", "[csf_skills]")
{
	CHECK(csfConfigSkillIds("{").error() == "is not valid JSON");
	CHECK(csfConfigSkillIds("[]").error() == "has no \"skills\" list");
	CHECK(csfConfigSkillIds(R"({ "skills": {} })").error() == "has no \"skills\" list");
	CHECK(csfConfigSkillIds(config(R"({ "id": "a" }, { "name": "b" })")).error() == "skill 1 has no string \"id\"");
	CHECK(csfConfigSkillIds(config(R"({ "id": 3 })")).error() == "skill 0 has no string \"id\"");
	CHECK(csfConfigSkillIds(config(R"("a")")).error() == "skill 0 has no string \"id\"");
}

TEST_CASE("skill keys are found by skill ID without ASCII case", "[csf_skills]")
{
	CsfSkillKeys keys;
	keys.add("skyrimacrobatics", { "acrobatics" });

	CHECK(keys.find("acrobatics") == "skyrimacrobatics:acrobatics");
	CHECK(keys.find("Acrobatics") == "skyrimacrobatics:acrobatics");
	CHECK(keys.find("climbing") == std::nullopt);
	CHECK(keys.size() == 1);
	CHECK(keys.problems().empty());
}

TEST_CASE("a skill ID that two configs define gets no key", "[csf_skills]")
{
	CsfSkillKeys keys;
	keys.add("first", { "acrobatics", "climbing" });
	keys.add("second", { "Acrobatics" });
	keys.add("third", { "acrobatics" });

	CHECK(keys.find("acrobatics") == std::nullopt);
	CHECK(keys.find("climbing") == "first:climbing");
	CHECK(keys.size() == 1);
	CHECK(keys.problems() == Ids{
								 R"(skill "Acrobatics" is defined as first:acrobatics and as second:Acrobatics; it gets no key)",
								 R"(skill "acrobatics" is defined once more as third:acrobatics; it gets no key)",
							 });
}

TEST_CASE("a skill ID that one config names twice keeps its key", "[csf_skills]")
{
	CsfSkillKeys keys;
	keys.add("first", { "acrobatics", "acrobatics" });

	CHECK(keys.find("acrobatics") == "first:acrobatics");
	CHECK(keys.problems().empty());
}

TEST_CASE("a skill that gives no valid key gets none", "[csf_skills]")
{
	CsfSkillKeys keys;
	keys.add("first", { "a:b", "" });

	CHECK(keys.size() == 0);
	CHECK(keys.problems() == Ids{
								 R"(first: skill "a:b" gives no key "<file>:<skill ID>")",
								 R"(first: skill "" gives no key "<file>:<skill ID>")",
							 });
}

TEST_CASE("the CSF config folder names each skill by its file", "[csf_skills]")
{
	const TempFolder folder;
	folder.write("skyrimacrobatics.json", config(R"({ "id": "acrobatics" })"));
	folder.write("Fishing.JSON", config(R"({ "id": "fishing" }, { "id": "angling" })"));
	folder.write("notes.txt", config(R"({ "id": "notes" })"));
	folder.write("sub/inner.json", config(R"({ "id": "inner" })"));

	const auto keys = readCsfSkillKeys(folder.path());

	CHECK(keys.find("acrobatics") == "skyrimacrobatics:acrobatics");
	CHECK(keys.find("fishing") == "Fishing:fishing");
	CHECK(keys.find("angling") == "Fishing:angling");
	CHECK(keys.find("notes") == std::nullopt);
	CHECK(keys.find("inner") == std::nullopt);
	CHECK(keys.size() == 3);
	CHECK(keys.problems().empty());
}

TEST_CASE("a config in the folder that is no CSF config is a problem", "[csf_skills]")
{
	const TempFolder folder;
	folder.write("broken.json", "{");
	folder.write("good.json", config(R"({ "id": "acrobatics" })"));

	const auto keys = readCsfSkillKeys(folder.path());

	CHECK(keys.find("acrobatics") == "good:acrobatics");
	CHECK(keys.problems() == Ids{ "broken.json: is not valid JSON" });
}

TEST_CASE("a missing CSF config folder gives no keys and no problem", "[csf_skills]")
{
	const TempFolder folder;

	const auto keys = readCsfSkillKeys(folder.path() / "CustomSkills");

	CHECK(keys.size() == 0);
	CHECK(keys.problems().empty());
}
