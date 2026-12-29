#include "MigrationFile.h"

#include <BECore/Config/ContentVersion.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Migrate/MigrationRegistry.h>
#include <BECore/Migrate/XmlTextDocument.h>
#include <BECore/Reflection/ReaderLimits.h>

namespace BECore::Migrate {

    namespace {

        constexpr StringView kDecimalDigits = "0123456789";

        /// The version @p root records in @p attribute; a malformed one, 0 or one past @p latest is the reason it cannot be migrated
        std::expected<uint32_t, String> ReadVersion(const XmlTextElement& root, StringView attribute, uint32_t latest) {
            const Optional<String> text = root.Get(attribute);
            if (!text) {
                return kUnversionedContentVersion;
            }
            if (text->empty() || text->find_first_not_of(kDecimalDigits.data(), 0, kDecimalDigits.size()) != String::npos) {
                return std::unexpected(Format("{}=\"{}\" is not a number", attribute, *text));
            }
            // All digits, so a number that does not parse is only too large
            const Optional<uint32_t> version = StringUtils::ParseNumber<uint32_t>(*text);
            if (version && *version < kUnversionedContentVersion) {
                return std::unexpected(Format("{}=\"{}\" is older than the first version ({}); no step moves it", attribute, *text, kUnversionedContentVersion));
            }
            if (!version || *version > latest) {
                return std::unexpected(Format("{}=\"{}\" is newer than this tool knows ({}): update the engine", attribute, *text, latest));
            }
            return *version;
        }

        String VersionError(StringView rel, const XmlTextElement& root, StringView reason) {
            return Format("{}:{}: {}", rel, root.Line(), reason);
        }

        /// Gives @p result the new text @p text, unless the engine's readers would refuse it for its size; false with the reason then
        bool SetNewText(MigrationFileResult& result, String text) {
            if (text.size() > ReaderLimits::kMaxXmlDocumentBytes) {
                result.error = Format("{}: the migrated text is {} bytes, over the {} of an XML document: not written", result.rel, text.size(), ReaderLimits::kMaxXmlDocumentBytes);
                return false;
            }
            result.after = std::move(text);
            return true;
        }

    }  // namespace

    MigrationFileResult ProcessContentFile(StringView rel, StringView bytes, const MigrationRegistry& registry) {
        MigrationFileResult result;
        result.rel = String(rel);
        auto parsed = XmlTextDocument::Parse(bytes);
        if (!parsed) {
            result.error = Format("{}:{}", rel, parsed.error().ToString());
            return result;
        }
        XmlTextDocument& document = **parsed;
        XmlTextElement& root = document.Root();
        bool stamped = false;
        for (const MigrationTrack& track : registry.Tracks()) {
            const String attribute = track.VersionAttribute();
            const std::expected<uint32_t, String> version = ReadVersion(root, attribute, track.Latest());
            if (!version) {
                result.error = VersionError(rel, root, version.error());
                return result;
            }
            uint32_t reached = *version;
            for (const MigrationStep& step : track.StepsFrom(*version)) {
                MigrationContext context;
                step.run(document, context);
                if (!context.Failures().empty()) {
                    for (MigrationNote& note : context.Failures()) {
                        result.failures.push_back(MigrationFailure{step, std::move(note)});
                    }
                    return result;
                }
                result.applied.push_back(MigrationApplied{step, std::move(context.Notes())});
                ++reached;
            }
            if (reached != *version) {
                root.Set(attribute, ToString(reached));
                stamped = true;
            }
        }
        if (stamped) {
            SetNewText(result, document.ToText());
        }
        return result;
    }

    MigrationFileResult ProcessDocumentFile(StringView rel, StringView bytes, const MigrationRegistry& registry) {
        MigrationFileResult result;
        result.rel = String(rel);
        auto parsed = XmlTextDocument::Parse(bytes);
        if (!parsed) {
            result.error = Format("{}:{}", rel, parsed.error().ToString());
            return result;
        }
        XmlTextDocument& document = **parsed;
        const StringView fileName = rel.substr(rel.find_last_of('/') + 1);
        String name(fileName);
        String text(bytes);
        for (const MigrationTrack& track : registry.Tracks()) {
            for (const MigrationStep& step : track.steps) {
                if (step.documents == nullptr) {
                    continue;
                }
                MigrationContext context;
                step.documents(document, name, context);
                if (!context.Failures().empty()) {
                    for (MigrationNote& note : context.Failures()) {
                        result.failures.push_back(MigrationFailure{step, std::move(note)});
                    }
                    return result;
                }
                String changed = document.ToText();
                const Optional<String>& renamedTo = context.RenamedTo();
                if (changed != text || renamedTo || !context.Notes().empty()) {
                    result.applied.push_back(MigrationApplied{step, std::move(context.Notes())});
                    text = std::move(changed);
                }
                if (renamedTo) {
                    name = *renamedTo;
                }
            }
        }
        const bool renamed = StringView(name) != fileName;
        if ((renamed || StringView(text) != bytes) && !SetNewText(result, std::move(text))) {
            // No new name either: the run would judge it and put its own reason in place of this one
            return result;
        }
        if (renamed) {
            result.renamedTo = std::move(name);
        }
        return result;
    }

    Optional<MigrationFileResult> ProcessManifest(StringView rel, StringView bytes, const MigrationRegistry& registry) {
        auto parsed = XmlTextDocument::Parse(bytes);
        if (!parsed) {
            // Too long to be read, so it cannot say what it is; passed over, the engine would refuse the project at load
            if (bytes.size() > ReaderLimits::kMaxXmlDocumentBytes) {
                MigrationFileResult refused;
                refused.rel = String(rel);
                refused.error = Format("{}:{}", rel, parsed.error().ToString());
                return refused;
            }
            return std::nullopt;
        }
        XmlTextElement& root = (*parsed)->Root();
        if (StringView(root.Name()) != kProjectManifestElement || !root.Has(kProjectStartSceneAttribute)) {
            return std::nullopt;
        }
        MigrationFileResult result;
        result.rel = String(rel);
        const uint32_t latest = registry.EngineTrack().Latest();
        const Optional<String> recorded = root.Get(kContentVersionAttribute);
        if (recorded) {
            const std::expected<uint32_t, String> version = ReadVersion(root, kContentVersionAttribute, latest);
            if (!version) {
                result.error = VersionError(rel, root, version.error());
                return result;
            }
            if (*version == latest) {
                return result;
            }
        }
        result.manifestStamp = Format("{} {} to {}", kContentVersionAttribute, recorded ? StringView(*recorded) : StringView("absent"), latest);
        root.Set(kContentVersionAttribute, ToString(latest));
        SetNewText(result, (*parsed)->ToText());
        return result;
    }

}  // namespace BECore::Migrate
