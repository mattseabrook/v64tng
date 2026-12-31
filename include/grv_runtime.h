#ifndef GRV_RUNTIME_H
#define GRV_RUNTIME_H

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include <utility>

#include "cell_puzzle.h"
#include "grv_random.h"
#include "grv_hotspot.h"

// A view into a mapped local instruction or a copied persistent declaration.
// Geometry is decoded on demand from the native hotspot policy.
class GrvHotspotView
{
public:
	[[nodiscard]] uint16_t left() const;
	[[nodiscard]] uint16_t top() const;
	[[nodiscard]] uint16_t right() const;
	[[nodiscard]] uint16_t bottom() const;
	[[nodiscard]] uint16_t target() const;
	[[nodiscard]] uint8_t cursor() const;
	[[nodiscard]] uint16_t instructionOffset() const { return offset_; }
	[[nodiscard]] bool contains(uint16_t x, uint16_t y) const;

private:
	friend class GrvRuntime;
	GrvHotspotView(std::span<const uint8_t> instruction, uint16_t offset,
		GrvHotspotConvention convention)
		: instruction_(instruction), offset_(offset), convention_(convention) {}

	std::span<const uint8_t> instruction_;
	uint16_t offset_ = 0;
	GrvHotspotConvention convention_ = GrvHotspotConvention::Dos;
};

struct GrvResource
{
	std::string_view archive;
	std::array<char, 13> filename{};

	[[nodiscard]] std::string_view name() const;
	[[nodiscard]] std::string stem() const;
};

struct GrvBootResources
{
	uint16_t song = 0;
	uint16_t backgroundSong = 0;
};

struct GrvVideoCommand
{
	uint16_t ref = 0;
	uint16_t flags = 0;
	uint8_t rateOverride = 0;
};

struct GrvCopyRectCommand
{
	uint16_t left = 0;
	uint16_t top = 0;
	uint16_t right = 0;
	uint16_t bottom = 0;
};

struct GrvPrintCommand
{
	std::string text;
};

struct GrvSleepCommand
{
	uint16_t ticks = 0;
};

struct GrvPlaySongCommand
{
	uint16_t ref = 0;
};

struct GrvSetBackgroundSongCommand
{
	uint16_t ref = 0;
};

struct GrvPlayCdCommand
{
	uint8_t selection = 0;
};

struct GrvCopyBackgroundCommand {};
struct GrvPaletteMergeOnceCommand {};
struct GrvPaletteFadeOutCommand {};

using GrvPresentationCommand = std::variant<
	GrvVideoCommand,
	GrvCopyBackgroundCommand,
	GrvCopyRectCommand,
	GrvPrintCommand,
	GrvSleepCommand,
	GrvPlaySongCommand,
	GrvSetBackgroundSongCommand,
	GrvPlayCdCommand,
	GrvPaletteMergeOnceCommand,
	GrvPaletteFadeOutCommand>;

struct GrvTransition
{
	std::vector<GrvVideoCommand> videos;
	std::vector<GrvPresentationCommand> commands;
	bool ended = false;
};

struct GrvBoot
{
	GrvBootResources resources;
	GrvTransition transition;
};

enum class GrvSaveConvention
{
	Auto,
	Dos,
	Windows
};

class GrvRuntime
{
public:
	static std::expected<GrvRuntime, std::string> load(
		const std::filesystem::path &scriptPath,
		const std::filesystem::path &assetRoot,
		GrvSaveConvention saveConvention = GrvSaveConvention::Auto,
		CellPuzzle::Flavor microscopeFlavor = CellPuzzle::Flavor::Dos,
		GrvHotspotConvention hotspotConvention = GrvHotspotConvention::Dos);

	[[nodiscard]] std::expected<GrvBoot, std::string> boot();
	[[nodiscard]] std::optional<GrvHotspotView> hotspotAt(
		int clientX, int clientY, int clientWidth, int clientHeight) const;
	[[nodiscard]] std::optional<uint16_t> activateAt(
		int clientX, int clientY, int clientWidth, int clientHeight);
	// Target of the native 640x80 top-bar hotspot discarded by v64tng's
	// 640x320 presentation, evaluated against the currently active input loop.
	[[nodiscard]] std::optional<uint16_t> topBarTarget() const;
	[[nodiscard]] std::expected<GrvTransition, std::string> follow(uint16_t target);
	[[nodiscard]] std::expected<std::optional<GrvTransition>, std::string>
		handleKey(uint8_t key);
	// Native MAZE.GRV completion sequence, if the parked script supports it.
	[[nodiscard]] std::optional<uint16_t> mazeCryptExit() const;
	[[nodiscard]] std::optional<GrvTransition> resumeSolvedMaze();
	// Development command; invoked only by the tilde console.
	[[nodiscard]] std::expected<GrvTransition, std::string> solvePuzzle();
	[[nodiscard]] std::optional<GrvResource> resolve(uint16_t ref) const;
	[[nodiscard]] uint16_t activeLoop() const { return activeLoop_; }
	// True while a room script runs as a LOADSCRIPT child of SCRIPT.GRV —
	// definitive proof the player has left the top-level title menu.
	[[nodiscard]] bool inChildScript() const { return parentScript_.has_value(); }
	[[nodiscard]] std::span<const uint8_t> variables() const { return variables_; }
	// v64tng-only companion data may observe successful native save/load I/O.
	using SaveObserver = std::function<std::expected<void, std::string>(bool loading, uint8_t slot,
		const std::filesystem::path &path, std::span<const uint8_t> payload)>;
	void setSaveObserver(SaveObserver observer) { saveObserver_ = std::move(observer); }
	// Returns v64tng display style numbers; GrvHotspotView retains native numbers.
	[[nodiscard]] uint16_t cursorStyleAt(
		int clientX, int clientY, int clientWidth, int clientHeight) const;

private:
	struct ParentScript
	{
		std::shared_ptr<const uint8_t> owner;
		std::span<const uint8_t> bytes;
		std::filesystem::path path;
		uint16_t returnPc = 0;
		size_t stackCheckpoint = 0;
		std::array<uint8_t, 0x180> localVariables{};
	};

	std::expected<bool, std::string> executeUntilInputLoop(uint16_t entry);
	std::optional<GrvHotspotView> hotspotAtCanonical(uint16_t x, uint16_t y) const;
	std::optional<GrvHotspotView> persistentHotspotAt(uint16_t x, uint16_t y) const;
	std::optional<size_t> inputInstructionNext(size_t pc) const;
	void setPersistentHotspot(size_t index, size_t pc, size_t next);
	std::optional<uint8_t> decodeChar(
		size_t &encoded, uint8_t &last, bool allowGrid,
		bool limitValue, bool limitVariable) const;
	bool sequenceEquals(uint16_t variable, size_t encoded) const;
	bool sequenceAnyGreater(uint16_t variable, size_t encoded) const;
	bool sequenceAnyLess(uint16_t variable, size_t encoded) const;
	size_t loadSequence(uint16_t variable, size_t encoded);
	std::expected<std::string, std::string> interpolateString(size_t encoded) const;
	std::expected<uint16_t, std::string> resolveVideoName(
		std::string_view name) const;
	std::expected<void, std::string> checkValidSaves();
	std::expected<void, std::string> loadGame(uint8_t slot);
	std::expected<void, std::string> saveGame(uint8_t slot);
	[[nodiscard]] std::filesystem::path savePath(
		uint8_t slot, GrvSaveConvention convention) const;
	[[nodiscard]] static size_t savePayloadSize(GrvSaveConvention convention);
	[[nodiscard]] std::optional<GrvSaveConvention> detectSaveConvention(
		uint8_t slot) const;
	[[nodiscard]] std::string unimplementedOpcode(
		uint8_t raw, uint16_t pc) const;

	using ResourceTable = std::array<std::vector<std::array<char, 13>>, 64>;
	std::shared_ptr<const ResourceTable> resources_;
	// Every opcode advances the generation (the native timer is also a write).
	// This coarser invalidation covers all variable and script mutation sites.
	uint64_t inputGeneration_ = 0;
	mutable uint64_t cachedInputGeneration_ = ~uint64_t{0};
	mutable std::vector<size_t> cachedInputInstructions_;
	mutable std::optional<size_t> cachedInputError_;
	mutable uint64_t cachedTopBarGeneration_ = ~uint64_t{0};
	mutable std::optional<uint16_t> cachedTopBarTarget_;
	void cacheInputInstructions() const;

	std::shared_ptr<const uint8_t> owner_;
	std::span<const uint8_t> bytes_;
	std::filesystem::path scriptPath_;
	std::filesystem::path assetRoot_;
	GrvSaveConvention saveConvention_ = GrvSaveConvention::Auto;
	std::array<std::optional<GrvSaveConvention>, 10> slotSaveConventions_{};
	SaveObserver saveObserver_;
	std::optional<ParentScript> parentScript_;
	// V.EXE persists 0x523 bytes from its GRV state base; v32tng.exe persists
	// only the first 0x400.  Keep the larger native DOS block in memory and
	// select the on-disk extent from the detected per-slot convention.
	std::array<uint8_t, 0x523> variables_{};
	std::array<uint16_t, 32> callStack_{};
	size_t callDepth_ = 0;
	uint16_t activeLoop_ = 0;
	uint16_t songRef_ = 0;
	uint16_t backgroundSongRef_ = 0;
	uint16_t videoFlags_ = 0;
	uint8_t videoRateOverride_ = 0;
	uint8_t lastCursor_ = 0;
	std::vector<GrvVideoCommand> videoCommands_;
	std::vector<GrvPresentationCommand> presentationCommands_;
	bool ended_ = false;
	struct PersistentHotspot
	{
		// Native engines copy target/cursor values into global records. Script
		// offsets alone would be reinterpreted against a different LOADSCRIPT image.
		std::array<uint8_t, 4> instruction{};
		uint16_t offset = 0;
	};
	std::array<PersistentHotspot, 4> persistentHotspots_{};
	GrvRandom random_{std::random_device{}() | 1u};
	CellPuzzle cellPuzzle_;
	GrvHotspotConvention hotspotConvention_ = GrvHotspotConvention::Dos;
	CellPuzzle::Flavor microscopeFlavor_ = CellPuzzle::Flavor::Dos;
	// Native selection globals live outside the GRV variable/save block.
	CellPuzzle::Move lastMicroscopeMove_{0, 0, 1};
};

#endif // GRV_RUNTIME_H
