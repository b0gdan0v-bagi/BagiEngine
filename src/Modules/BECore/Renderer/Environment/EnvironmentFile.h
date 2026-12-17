#pragma once

#include <BECore/Renderer/Environment/EnvironmentData.h>
#include <BECore/Types/Types.h>
#include <cstdint>
#include <expected>

/**
 * The cooked environment: one `.env` file beside the image it was made from. The layout and who writes it: `Renderer/Environment/CLAUDE.md`.
 * The reader checks the whole file, so a loader may trust what it gets; the digest is no signature, a cooked file is content of the game.
 */
namespace BECore {

    /// Part of the source key: raise it when the cook (the bake included) starts to write something else, and every `.env` is stale
    inline constexpr uint32_t kEnvironmentCookVersion = 1;

    /// The version of the file layout; a reader refuses another
    inline constexpr uint32_t kEnvironmentFileVersion = 1;

    /// The longest source key a file may carry
    inline constexpr size_t kEnvironmentMaxKeyLength = 2048;

    /// The path of the cooked file of the image at @p sourcePath: `.env` after the whole name, so `sky.hdr` and `sky.skybox.xml` do not share one
    [[nodiscard]] String CookedEnvironmentPath(StringView sourcePath);

    /// The source key of an environment made from @p sources (the bytes of every file it reads, in order): the cook version, the limits the bake
    /// has, then the size and SHA-256 of each file. A cooked file is current only while its key is this text
    [[nodiscard]] String EnvironmentSourceKey(Span<const Span<const uint8_t>> sources);

    /// The bytes of the file of @p data with @p sourceKey in it. @p data must pass `Validate()`, and the key must be at most
    /// `kEnvironmentMaxKeyLength` long: both are the writer's contract, checked by an assert
    [[nodiscard]] Vector<uint8_t> WriteEnvironmentFile(const EnvironmentData& data, StringView sourceKey);

    /// The data of a file, checked whole: magic, version, every field against its limit and against the length of the file (before anything is
    /// allocated), the digest, and `EnvironmentData::Validate()`. The error is a line for a log
    [[nodiscard]] std::expected<EnvironmentData, String> ReadEnvironmentFile(Span<const uint8_t> file);

    /// The source key a file stores, from a file that has the engine's magic and a whole header, damaged or not (nothing else is checked)
    [[nodiscard]] Optional<String> ReadEnvironmentSourceKey(Span<const uint8_t> file);

    /// Whether @p file is a cooked environment of the engine, whole or damaged: what the cook may write over or remove
    [[nodiscard]] bool HasEnvironmentSourceKey(Span<const uint8_t> file);

}  // namespace BECore
