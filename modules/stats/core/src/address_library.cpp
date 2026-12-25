#include "tom/stats/core/address_library.h"

#include <cstddef>
#include <cstring>
#include <format>
#include <optional>

namespace tom::stats
{
namespace
{
constexpr std::int32_t kSparseFormat1 = 1;
constexpr std::int32_t kSparseFormat2 = 2;
constexpr std::int32_t kDenseFormat = 5;
// The length of the dense format's name field.
constexpr std::size_t kDenseNameLength = 64;

constexpr auto kTruncated = "the file is truncated";

// Reads the file from front to back; every read fails past its end.
class Reader
{
public:
	explicit Reader(std::span<const std::uint8_t> bytes) :
		bytes_(bytes) {}

	std::optional<std::int32_t> readInt()
	{
		std::int32_t value = 0;
		if (bytes_.size() < sizeof(value)) {
			return std::nullopt;
		}
		std::memcpy(&value, bytes_.data(), sizeof(value));
		bytes_ = bytes_.subspan(sizeof(value));
		return value;
	}

	std::optional<std::uint8_t> readByte()
	{
		if (bytes_.empty()) {
			return std::nullopt;
		}
		const auto value = bytes_.front();
		bytes_ = bytes_.subspan(1);
		return value;
	}

	bool skip(std::size_t count)
	{
		if (count > bytes_.size()) {
			return false;
		}
		bytes_ = bytes_.subspan(count);
		return true;
	}

	[[nodiscard]] std::size_t left() const { return bytes_.size(); }

private:
	std::span<const std::uint8_t> bytes_;
};

std::string versionText(const GameVersion& version)
{
	return std::format("{}.{}.{}.{}", version[0], version[1], version[2], version[3]);
}

std::expected<void, std::string> checkVersion(Reader& reader, const GameVersion& game)
{
	GameVersion version{};
	for (auto& part : version) {
		const auto value = reader.readInt();
		if (!value) {
			return std::unexpected(kTruncated);
		}
		// As the library reads it.
		part = static_cast<std::uint16_t>(*value);
	}
	if (version != game) {
		return std::unexpected(
			std::format("the file is for game version {}, not {}", versionText(version), versionText(game)));
	}
	return {};
}

// A count in the header, which must be above 0.
std::expected<std::size_t, std::string> readCount(Reader& reader, const char* name)
{
	const auto count = reader.readInt();
	if (!count) {
		return std::unexpected(kTruncated);
	}
	if (*count <= 0) {
		return std::unexpected(std::format("its {} is {}", name, *count));
	}
	return static_cast<std::size_t>(*count);
}

// The bytes that follow an entry's type byte for its ID or its offset, by the
// encoding in the type's low or high half; nullopt for an unknown encoding.
std::optional<std::size_t> encodedLength(unsigned encoding)
{
	constexpr std::array<std::size_t, 8> kLengths{ 8, 0, 1, 1, 2, 2, 2, 4 };
	if (encoding >= kLengths.size()) {
		return std::nullopt;
	}
	return kLengths[encoding];
}

// Formats 1 and 2: a name of any length, then entries of variable length.
std::expected<void, std::string> checkSparse(Reader& reader)
{
	const auto nameLength = reader.readInt();
	if (!nameLength || *nameLength < 0 || !reader.skip(static_cast<std::size_t>(*nameLength))) {
		return std::unexpected(kTruncated);
	}
	// The library divides by the pointer size.
	if (const auto pointerSize = readCount(reader, "pointer size"); !pointerSize) {
		return std::unexpected(pointerSize.error());
	}
	const auto count = readCount(reader, "address count");
	if (!count) {
		return std::unexpected(count.error());
	}
	for (std::size_t i = 0; i < *count; ++i) {
		const auto type = reader.readByte();
		if (!type) {
			return std::unexpected(kTruncated);
		}
		// The top bit only says that the offset counts in pointers.
		const auto idLength = encodedLength(*type & 0xFU);
		const auto offsetLength = encodedLength((*type >> 4U) & 0x7U);
		if (!idLength || !offsetLength) {
			return std::unexpected(std::format("entry {} has the unknown type {:#x}", i, *type));
		}
		if (!reader.skip(*idLength + *offsetLength)) {
			return std::unexpected(kTruncated);
		}
	}
	return {};
}

// Format 5: a name of fixed length, then one 32-bit offset per ID.
std::expected<void, std::string> checkDense(Reader& reader)
{
	// The pointer size and the data format, which the library does not use.
	if (!reader.skip(kDenseNameLength) || !reader.readInt() || !reader.readInt()) {
		return std::unexpected(kTruncated);
	}
	const auto count = readCount(reader, "offset count");
	if (!count) {
		return std::unexpected(count.error());
	}
	if (reader.left() / sizeof(std::uint32_t) < *count) {
		return std::unexpected(kTruncated);
	}
	return {};
}
}

std::expected<void, std::string> checkAddressLibrary(std::span<const std::uint8_t> file, const GameVersion& game)
{
	Reader     reader{ file };
	const auto format = reader.readInt();
	if (!format) {
		return std::unexpected(kTruncated);
	}
	if (*format != kSparseFormat1 && *format != kSparseFormat2 && *format != kDenseFormat) {
		return std::unexpected(std::format("its format {} is unknown", *format));
	}
	if (const auto version = checkVersion(reader, game); !version) {
		return version;
	}
	return *format == kDenseFormat ? checkDense(reader) : checkSparse(reader);
}

}
