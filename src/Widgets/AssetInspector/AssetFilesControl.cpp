#include "AssetFilesControl.h"

#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Edit/CommandHistory.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Terrain/HeightField.h>
#include <BECore/Utils/AsciiText.h>
#include <BECore/Widgets/EditorDocuments.h>
#include <EASTL/algorithm.h>
#include <Generated/AssetFilesControl.gen.hpp>
#include <Widgets/AssetBrowser/AssetEvents.h>
#include <Widgets/AssetBrowser/AssetFileOps.h>
#include <Widgets/AssetBrowser/AssetImport.h>
#include <Widgets/AssetBrowser/AssetListing.h>
#include <Widgets/AssetBrowser/AssetMake.h>
#include <Widgets/AssetBrowser/AssetModelLods.h>
#include <Widgets/AssetBrowser/AssetReferences.h>
#include <Widgets/AssetBrowser/AssetReload.h>
#include <Widgets/AssetBrowser/LoadedTerrains.h>
#include <Widgets/AssetInspector/AssetInspectorControl.h>
#include <Widgets/AssetInspector/AssetInspectorWidget.h>
#include <Widgets/Feedback/AgentChanges.h>
#include <Widgets/Feedback/ProjectHistorySession.h>

namespace BECore {

    namespace {

        constexpr StringView kListMethod = "asset_list";
        constexpr StringView kImportMethod = "asset_import";
        constexpr StringView kMakeMethod = "asset_make";
        constexpr StringView kDeleteMethod = "asset_delete";
        constexpr StringView kModelCheckMethod = "model_check";
        constexpr StringView kModelLodsMethod = "model_make_lods";

        constexpr StringView kKindKey = "kind";
        constexpr StringView kFolderKey = "folder";
        constexpr StringView kNameKey = "name";
        constexpr StringView kLimitKey = "limit";
        constexpr StringView kSourceKey = "source";
        constexpr StringView kSpriteKey = "sprite";
        constexpr StringView kHeightMapKey = "heightMap";
        constexpr StringView kPathKey = "path";
        constexpr StringView kColorKey = "color";
        constexpr StringView kSizeKey = "size";
        constexpr StringView kPitchKey = "pitch";
        constexpr StringView kSecondsKey = "seconds";
        constexpr StringView kLevelsKey = "levels";
        constexpr StringView kReplaceKey = "replace";
        constexpr StringView kRatiosKey = "ratios";
        constexpr StringView kScreenSizesKey = "screenSizes";
        constexpr StringView kPersonAgreedKey = "personAgreed";
        constexpr StringView kSourcesKey = "sources";

        /// The users a refusal lists; the rest are counted
        constexpr size_t kMaxListedUsers = 8;

        constexpr StringView kAssetsRoot = "assets/";
        constexpr StringView kModelExtension = ".glb";

        constexpr StringView kInvalidParams = ControlErrors::kInvalidParams;

        /// A string member that may be left out (or null); a member of another type is the `invalid_params` that names it
        [[nodiscard]] std::expected<String, ControlError> OptionalString(JsonView params, StringView key) {
            const Optional<JsonView> found = FindParam(params, key);
            if (!found || found->IsNull()) {
                return String();
            }
            return RequireParamString(params, key);
        }

        struct StringParam {
            StringView key;
            String* target = nullptr;
        };

        /// A number member that may be left out (or null); a member of another type is the `invalid_params` that names it
        [[nodiscard]] Optional<ControlError> ReadOptionalNumber(JsonView params, StringView key, Optional<double>& target) {
            if (const Optional<JsonView> found = FindParam(params, key); found && !found->IsNull()) {
                target = GetParamNumber(params, key);
                if (!target) {
                    return MakeControlError(kInvalidParams, Format("'{}' must be a number", key));
                }
            }
            return std::nullopt;
        }

        /// A list of numbers that may be left out (or null); anything else is the `invalid_params` that names it
        [[nodiscard]] Optional<ControlError> ReadOptionalNumberList(JsonView params, StringView key, Vector<float>& target) {
            const Optional<JsonView> found = FindParam(params, key);
            if (!found || found->IsNull()) {
                return std::nullopt;
            }
            const ControlError refused = MakeControlError(kInvalidParams, Format("'{}' must be a list of numbers", key));
            if (!found->IsArray()) {
                return refused;
            }
            for (const JsonView item : found->Items()) {
                const Optional<double> number = item.AsDouble();
                if (!number) {
                    return refused;
                }
                target.push_back(static_cast<float>(*number));
            }
            return std::nullopt;
        }

        /// Reads each of @p params into its target; the first member of another type is the error
        [[nodiscard]] Optional<ControlError> ReadOptionalStrings(JsonView params, Span<const StringParam> reads) {
            for (const StringParam& read : reads) {
                std::expected<String, ControlError> text = OptionalString(params, read.key);
                if (!text) {
                    return text.error();
                }
                *read.target = std::move(*text);
            }
            return std::nullopt;
        }

        [[nodiscard]] StringView ErrorCodeOf(AssetImportCode code) {
            switch (code) {
                case AssetImportCode::InvalidParams:
                    return kInvalidParams;
                case AssetImportCode::SourceNotFound:
                    return AssetFilesControlErrors::kSourceNotFound;
                case AssetImportCode::UnsupportedAsset:
                    return AssetFilesControlErrors::kUnsupportedAsset;
                case AssetImportCode::AssetExists:
                    return AssetFilesControlErrors::kAssetExists;
                case AssetImportCode::SpriteExists:
                    return AssetFilesControlErrors::kSpriteExists;
                case AssetImportCode::AssetProtected:
                    return AssetFilesControlErrors::kAssetProtected;
                case AssetImportCode::ImportFailed:
                    break;
            }
            return AssetFilesControlErrors::kImportFailed;
        }

        void FillLevels(ArenaVector<ModelLevelAnswer>& answer, Span<const ModelLevel> levels) {
            answer.reserve(levels.size());
            for (const ModelLevel& level : levels) {
                ModelLevelAnswer& added = answer.emplace_back();
                added.screenSize = level.screenSize;
                added.triangles = level.triangles;
            }
        }

        [[nodiscard]] StringView ErrorCodeOf(AssetModelLodsCode code) {
            switch (code) {
                case AssetModelLodsCode::InvalidParams:
                    return kInvalidParams;
                case AssetModelLodsCode::NotFound:
                    return AssetInspectorControlErrors::kAssetNotFound;
                case AssetModelLodsCode::Unsupported:
                    return AssetFilesControlErrors::kUnsupportedAsset;
                case AssetModelLodsCode::Protected:
                    return AssetFilesControlErrors::kAssetProtected;
                case AssetModelLodsCode::Failed:
                    break;
            }
            return AssetFilesControlErrors::kImportFailed;
        }

        /// The answer for a model the engine read; the texts point into @p report, which must outlive the reply
        [[nodiscard]] ModelReportAnswer MakeModelAnswer(const ModelReport& report) {
            ModelReportAnswer answer;
            answer.clips = report.counts.clips;
            answer.collisionParts = report.counts.collisionParts;
            answer.images = report.counts.images;
            answer.joints = report.counts.joints;
            FillLevels(answer.levels, {report.levels.data(), report.levels.size()});
            answer.materials = report.counts.materials;
            answer.meshes = report.counts.meshes;
            answer.skins = report.counts.skins;
            answer.triangles = report.counts.triangles;
            answer.vertices = report.counts.vertices;
            answer.warnings.reserve(report.warnings.size());
            for (const String& warning : report.warnings) {
                answer.warnings.push_back(TextView(StringView(warning)));
            }
            return answer;
        }

        void HandleList(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kKindKey, kFolderKey, kNameKey, kLimitKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kListMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            AssetListQuery query;
            const StringParam reads[] = {{kKindKey, &query.kind}, {kFolderKey, &query.folder}, {kNameKey, &query.name}};
            if (const Optional<ControlError> refused = ReadOptionalStrings(call.Params(), reads)) {
                call.Fail(*refused);
                return;
            }
            if (const Optional<JsonView> limit = FindParam(call.Params(), kLimitKey); limit && !limit->IsNull()) {
                query.limit = GetParamInt(call.Params(), kLimitKey);
                if (!query.limit) {
                    call.Fail(kInvalidParams, "'limit' must be an integer");
                    return;
                }
            }
            const TextureLibrary& library = widget.GetTextureLibrary();
            const std::expected<AssetListAnswer, String> answer = ListAssets(widget.GetHost().Files(), &library, query);
            if (!answer) {
                call.Fail(kInvalidParams, answer.error());
                return;
            }
            call.ReplyObject(*answer);
        }

        /// A boolean member that may be left out (or null); a member of another type is the `invalid_params` that names it
        [[nodiscard]] Optional<ControlError> ReadOptionalBool(JsonView params, StringView key, bool& target) {
            if (const Optional<JsonView> found = FindParam(params, key); found && !found->IsNull()) {
                const Optional<bool> value = GetParamBool(params, key);
                if (!value) {
                    return MakeControlError(kInvalidParams, Format("'{}' must be true or false", key));
                }
                target = *value;
            }
            return std::nullopt;
        }

        /// Whether @p path may be written over: an agent made what it holds, the person keeps agent changes without asking, or said yes to this one.
        /// The answer is the restore point that holds the file as it is, none when no point does
        [[nodiscard]] std::expected<Optional<uint64_t>, ControlError> CheckReplaceConsent(StringView path, bool personAgreed) {
            const ProjectHistory* const history = ProjectHistorySession::GetInstance().FindHistory();
            const Optional<ProjectFileCopy> copy = history != nullptr ? history->FindCopy(path) : std::nullopt;
            if (!personAgreed && !(copy && IsAgentAuthor(copy->author)) && !AgentChanges::GetInstance().IsAutoKeep()) {
                const StringView why = copy ? StringView("is not a file an agent made, and replacing it changes the person's work; a restore point keeps the old version")
                                            : StringView("has no restore point (no history of this project, or none holds the file), so only git would bring it back");
                return std::unexpected(
                    MakeControlError(AssetFilesControlErrors::kNeedsConsent, Format("'{}' {}: ask the person, and when they agree repeat the call with personAgreed=true", path, why)));
            }
            return copy ? Optional<uint64_t>(copy->point) : std::nullopt;
        }

        /// What `asset_import` and `asset_make` write through: the widget's library and the host's cache
        template <typename TWrite>
        [[nodiscard]] std::expected<AssetImported, AssetImportError> WriteWithServices(AssetInspectorWidget& widget, TWrite&& write) {
            const auto save = [&widget]() { return widget.SaveTextureLibrary(); };
            const auto evict = [&widget](StringView path) { widget.GetHost().Evict(path); };
            const auto takeIn = [&widget](PoolString path) { widget.GetHost().TakeIn(path); };
            return write(AssetImportServices{&widget.GetTextureLibrary(), save, evict, ReloadLoadedTerrains, takeIn});
        }

        /// The members a single import and a file of a batch share; the texts point into @p imported
        template <typename TAnswer>
        void FillImported(TAnswer& answer, const AssetImported& imported) {
            answer.bytes = imported.bytes;
            answer.height = imported.height;
            answer.kind = imported.kind;
            if (imported.model) {
                answer.model = MakeModelAnswer(*imported.model);
            }
            answer.path = TextView(StringView(imported.path));
            answer.replaced = imported.replaced;
            if (!imported.warnings.empty()) {
                answer.warnings.emplace();
                for (const String& warning : imported.warnings) {
                    answer.warnings->push_back(TextView(StringView(warning)));
                }
            }
            answer.width = imported.width;
        }

        /// What follows the writes of one call, however many files it brought
        void ReportWritten(ControlService& service, AssetInspectorWidget& widget, Span<const String> written) {
            if (written.empty()) {
                return;
            }
            widget.AssetFilesChanged();
            for (const String& path : written) {
                service.ReportFileTouch(StringView(path), ControlFileChange::PastUndo);
            }
        }

        /// The answer of a write that was done; the texts point into @p imported
        void ReplyImported(ControlCall& call, ControlService& service, AssetInspectorWidget& widget, const AssetImported& imported, Optional<uint64_t> restorePoint) {
            ReportWritten(service, widget, {imported.written.data(), imported.written.size()});

            AssetImportAnswer answer;
            FillImported(answer, imported);
            answer.restorePoint = restorePoint;
            answer.savedLibrary = imported.savedLibrary;
            if (imported.sprite) {
                answer.sprite = TextView(StringView(*imported.sprite));
            }
            for (const String& path : imported.written) {
                answer.written.push_back(TextView(StringView(path)));
            }
            call.ReplyObject(answer);
        }

        struct ImportOutcome {
            AssetImported imported;
            Optional<uint64_t> restorePoint;  ///< of a replaced file
        };

        /// One file of a call: judged, allowed and written. A point of the files has to be made already when the request replaces
        [[nodiscard]] std::expected<AssetImportPlan, ControlError> PlanImport(AssetInspectorWidget& widget, const AssetImportRequest& request) {
            std::expected<AssetImportPlan, AssetImportError> plan = CheckAssetImport(widget.GetHost().Files(), request, &widget.GetTextureLibrary());
            if (!plan) {
                return std::unexpected(MakeControlError(ErrorCodeOf(plan.error().code), std::move(plan.error().message)));
            }
            return std::move(*plan);
        }

        [[nodiscard]] std::expected<ImportOutcome, ControlError> WritePlan(AssetInspectorWidget& widget, AssetImportPlan plan, bool personAgreed) {
            ImportOutcome outcome;
            if (plan.replaced) {
                const auto consent = CheckReplaceConsent(plan.path, personAgreed);
                if (!consent) {
                    return std::unexpected(consent.error());
                }
                outcome.restorePoint = *consent;
            }
            std::expected<AssetImported, AssetImportError> imported = WriteWithServices(widget, [&plan](const AssetImportServices& services) { return WriteAsset(std::move(plan), services); });
            if (!imported) {
                return std::unexpected(MakeControlError(ErrorCodeOf(imported.error().code), std::move(imported.error().message)));
            }
            if (imported->replaced && !outcome.restorePoint) {
                imported->warnings.push_back(Format("No restore point holds the old version of '{}': git is the way back", imported->path));
            }
            outcome.imported = std::move(*imported);
            return outcome;
        }

        void ImportOne(ControlCall& call, ControlService& service, AssetInspectorWidget& widget, const AssetImportRequest& request, bool personAgreed) {
            std::expected<AssetImportPlan, ControlError> plan = PlanImport(widget, request);
            if (!plan) {
                call.Fail(plan.error());
                return;
            }
            if (plan->replaced) {
                ProjectHistorySession::GetInstance().KeepNow("Before replacing {}"_format(plan->path));
            }
            const std::expected<ImportOutcome, ControlError> outcome = WritePlan(widget, std::move(*plan), personAgreed);
            if (!outcome) {
                call.Fail(outcome.error());
                return;
            }
            ReplyImported(call, service, widget, outcome->imported, outcome->restorePoint);
        }

        /// Every file of @p sources under the request's other members, one refusal stopping none of the rest
        void ImportBatch(ControlCall& call, ControlService& service, AssetInspectorWidget& widget, AssetImportRequest request, Span<const String> sources, Span<const String> skipped,
                         bool personAgreed) {
            if (request.replace) {
                ProjectHistorySession::GetInstance().KeepNow("Before replacing {} files"_format(sources.size()));
            }

            Vector<std::expected<ImportOutcome, ControlError>> outcomes;
            outcomes.reserve(sources.size());
            HashSet<String> targets;
            Vector<String> written;
            for (const String& source : sources) {
                request.source = source;
                std::expected<AssetImportPlan, ControlError> plan = PlanImport(widget, request);
                if (!plan) {
                    outcomes.push_back(std::unexpected(plan.error()));
                    continue;
                }
                const String target = AsciiText::ToLowerString(plan->path);
                if (targets.find(target) != targets.end()) {
                    outcomes.push_back(std::unexpected(MakeControlError(AssetFilesControlErrors::kAssetExists, "'{}' is the target of an earlier source of this call"_format(plan->path))));
                    continue;
                }
                outcomes.push_back(WritePlan(widget, std::move(*plan), personAgreed));
                if (const auto& outcome = outcomes.back()) {
                    targets.insert(target);
                    for (const String& path : outcome->imported.written) {
                        if (eastl::find(written.begin(), written.end(), path) == written.end()) {
                            written.push_back(path);
                        }
                    }
                }
            }
            ReportWritten(service, widget, {written.data(), written.size()});

            AssetImportBatchAnswer answer;
            answer.results.reserve(sources.size());
            for (size_t i = 0; i < sources.size(); ++i) {
                AssetImportResult& result = answer.results.emplace_back();
                result.source = TextView(StringView(sources[i]));
                const std::expected<ImportOutcome, ControlError>& outcome = outcomes[i];
                if (!outcome) {
                    ++answer.failed;
                    result.error.emplace();
                    result.error->code = TextView(StringView(outcome.error().code));
                    result.error->message = TextView(StringView(outcome.error().message));
                    continue;
                }
                ++answer.imported;
                result.ok = true;
                FillImported(result, outcome->imported);
                if (outcome->restorePoint) {
                    answer.restorePoint = outcome->restorePoint;
                }
            }
            if (!skipped.empty()) {
                answer.skipped.emplace();
                for (const String& name : skipped) {
                    answer.skipped->push_back(TextView(StringView(name)));
                }
            }
            for (const String& path : written) {
                answer.written.push_back(TextView(StringView(path)));
            }
            call.ReplyObject(answer);
        }

        /// The list member `sources`, none when it is left out
        [[nodiscard]] std::expected<Optional<Vector<String>>, ControlError> ReadSources(JsonView params) {
            const Optional<JsonView> found = FindParam(params, kSourcesKey);
            if (!found || found->IsNull()) {
                return Optional<Vector<String>>();
            }
            const ControlError refused = MakeControlError(kInvalidParams, Format("'{}' must be a list of 1 to {} paths", kSourcesKey, kMaxImportBatch));
            if (!found->IsArray()) {
                return std::unexpected(refused);
            }
            Vector<String> sources;
            for (const JsonView item : found->Items()) {
                String source;
                if (!item.ReadText(source) || sources.size() == kMaxImportBatch) {
                    return std::unexpected(refused);
                }
                sources.push_back(std::move(source));
            }
            if (sources.empty()) {
                return std::unexpected(refused);
            }
            return Optional<Vector<String>>(std::move(sources));
        }

        void HandleImport(ControlCall& call, ControlService& service, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kSourceKey, kSourcesKey, kFolderKey, kNameKey, kSpriteKey, kHeightMapKey, kReplaceKey, kPersonAgreedKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kImportMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            AssetImportRequest request;
            const StringParam reads[] = {{kSourceKey, &request.source}, {kFolderKey, &request.folder}, {kNameKey, &request.name}, {kSpriteKey, &request.sprite}};
            bool personAgreed = false;
            Optional<ControlError> refused = ReadOptionalStrings(call.Params(), reads);
            if (!refused) {
                refused = ReadOptionalBool(call.Params(), kHeightMapKey, request.heightMap);
            }
            if (!refused) {
                refused = ReadOptionalBool(call.Params(), kReplaceKey, request.replace);
            }
            if (!refused) {
                refused = ReadOptionalBool(call.Params(), kPersonAgreedKey, personAgreed);
            }
            if (refused) {
                call.Fail(*refused);
                return;
            }
            std::expected<Optional<Vector<String>>, ControlError> sources = ReadSources(call.Params());
            if (!sources) {
                call.Fail(sources.error());
                return;
            }
            if (sources->has_value() == !request.source.empty()) {
                call.Fail(kInvalidParams, Format("Give '{}' (a file or a folder) or '{}', one of the two", kSourceKey, kSourcesKey));
                return;
            }

            const bool folder = PathIsAbsolute(request.source) && IsDirectory(request.source);
            if (!folder && !sources->has_value()) {
                ImportOne(call, service, widget, request, personAgreed);
                return;
            }
            if (!request.name.empty() || !request.sprite.empty() || request.heightMap) {
                call.Fail(kInvalidParams, Format("'{}', '{}' and '{}' are of one file: import it on its own", kNameKey, kSpriteKey, kHeightMapKey));
                return;
            }
            Vector<String> skipped;
            if (folder) {
                std::expected<ImportFolderListing, AssetImportError> listing = ListImportFolder(request.source);
                if (!listing) {
                    call.Fail(ErrorCodeOf(listing.error().code), listing.error().message);
                    return;
                }
                *sources = std::move(listing->sources);
                skipped = std::move(listing->skipped);
            }
            ImportBatch(call, service, widget, std::move(request), {(*sources)->data(), (*sources)->size()}, {skipped.data(), skipped.size()}, personAgreed);
        }

        void HandleMake(ControlCall& call, ControlService& service, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kKindKey, kNameKey, kFolderKey, kSpriteKey, kColorKey, kSizeKey, kPitchKey, kSecondsKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kMakeMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            AssetMakeRequest request;
            const StringParam required[] = {{kKindKey, &request.kind}, {kNameKey, &request.name}};
            for (const StringParam& read : required) {
                std::expected<String, ControlError> text = RequireParamString(call.Params(), read.key);
                if (!text) {
                    call.Fail(text.error());
                    return;
                }
                *read.target = std::move(*text);
            }
            const StringParam reads[] = {{kFolderKey, &request.folder}, {kSpriteKey, &request.sprite}, {kColorKey, &request.color}};
            if (const Optional<ControlError> refused = ReadOptionalStrings(call.Params(), reads)) {
                call.Fail(*refused);
                return;
            }
            if (const Optional<JsonView> size = FindParam(call.Params(), kSizeKey); size && !size->IsNull()) {
                request.size = GetParamInt(call.Params(), kSizeKey);
                if (!request.size) {
                    call.Fail(kInvalidParams, "'size' must be an integer");
                    return;
                }
            }
            Optional<ControlError> refused = ReadOptionalNumber(call.Params(), kPitchKey, request.pitch);
            if (!refused) {
                refused = ReadOptionalNumber(call.Params(), kSecondsKey, request.seconds);
            }
            if (refused) {
                call.Fail(*refused);
                return;
            }

            const std::expected<AssetImported, AssetImportError> made =
                WriteWithServices(widget, [&widget, &request](const AssetImportServices& services) { return MakeAsset(widget.GetHost().Files(), request, services); });
            if (!made) {
                call.Fail(ErrorCodeOf(made.error().code), made.error().message);
                return;
            }
            ReplyImported(call, service, widget, *made, std::nullopt);
        }

        /// The first of @p names with the count of the rest
        [[nodiscard]] String ListSome(const Vector<String>& names) {
            String list;
            const size_t shown = eastl::min(names.size(), kMaxListedUsers);
            for (size_t i = 0; i < shown; ++i) {
                list.append(i == 0 ? "" : ", ");
                list.append(names[i]);
            }
            if (names.size() > shown) {
                list.append(Format(" and {} more", names.size() - shown));
            }
            return list;
        }

        /// Why the content does not let go of the asset @p path: saved files and scripts that name it, or that could not be read
        [[nodiscard]] Optional<ControlError> CheckUnused(const FileSystem& files, StringView path) {
            const AssetReferences content = FindAssetReferences(files, path);
            const AssetReferences scripts = FindScriptReferences(files, path);
            Vector<String> users;
            Vector<String> unchecked = content.unchecked;
            for (const AssetReferences* references : {&content, &scripts}) {
                for (const AssetUse& use : references->uses) {
                    users.push_back(Format("{} line {}", use.file, use.line));
                }
            }
            unchecked.insert(unchecked.end(), scripts.unchecked.begin(), scripts.unchecked.end());
            if (!users.empty()) {
                return MakeControlError(AssetFilesControlErrors::kAssetInUse, Format("'{}' is used by {}: take the use out and save, or leave the file", path, ListSome(users)));
            }
            if (!unchecked.empty()) {
                return MakeControlError(AssetFilesControlErrors::kCheckIncomplete, Format("'{}' may be in use: {} could not be read", path, ListSome(unchecked)));
            }
            return std::nullopt;
        }

        void HandleDelete(ControlCall& call, ControlService& service, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kPathKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kDeleteMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            const std::expected<String, ControlError> path = RequireParamString(call.Params(), kPathKey);
            if (!path) {
                call.Fail(path.error());
                return;
            }
            if (!StringView(*path).starts_with(kAssetsRoot)) {
                call.Fail(kInvalidParams, Format("'{}' is not under assets/: asset_delete removes files of the app's assets only", ShownClientText(*path)));
                return;
            }
            const FileSystem& files = widget.GetHost().Files();
            if (!IsListedAsset(files, *path)) {
                call.Fail(AssetInspectorControlErrors::kAssetNotFound, Format("There is no file '{}': write the path as asset_list or script_list gives it", ShownClientText(*path)));
                return;
            }
            if (const auto target = CheckAssetChange(files, *path); !target) {
                call.Fail(AssetFilesControlErrors::kAssetProtected, target.error());
                return;
            }
            // The reference check reads the saved files, and a later Save would write the path back
            for (const EditorDocumentState& document : CoreManager::GetEditorDocuments().Collect()) {
                if (document.dirty) {
                    call.Fail(AssetFilesControlErrors::kUnsavedChanges, Format("Save or revert the unsaved changes first ({})", document.id));
                    return;
                }
            }
            if (const Optional<ControlError> refused = CheckUnused(files, *path)) {
                call.Fail(*refused);
                return;
            }

            const std::expected<AssetFileChange, String> done = DeleteAsset(files, *path);
            if (!done) {
                call.Fail(AssetFilesControlErrors::kDeleteFailed, done.error());
                return;
            }
            widget.GetHost().Evict(*path);
            AssetMovedEvent::Emit(PoolString::Intern(*path), PoolString());
            widget.AssetFilesChanged();
            service.ReportFileTouch(StringView(*path), ControlFileChange::PastUndo);

            AssetDeleteAnswer answer;
            answer.lowerLayerShows = done->lowerLayerShows;
            answer.path = TextView(StringView(*path));
            call.ReplyObject(answer);
        }

        void HandleModelCheck(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kSourceKey};
            if (const Optional<ControlError> refused = CheckParamNames(call.Params(), kModelCheckMethod, keys)) {
                call.Fail(*refused);
                return;
            }
            const std::expected<String, ControlError> source = RequireParamString(call.Params(), kSourceKey);
            if (!source) {
                call.Fail(source.error());
                return;
            }
            const bool absolute = PathIsAbsolute(*source);
            if (!absolute && !(StringView(*source).starts_with(kAssetsRoot) && IsConfinedVirtualPath(*source))) {
                call.Fail(kInvalidParams, Format("The source '{}' is neither an absolute path of a file on this machine nor a virtual path under assets/", ShownClientText(*source)));
                return;
            }
            if (AsciiText::ToLowerString(PathExtension(*source)) != kModelExtension) {
                call.Fail(AssetFilesControlErrors::kUnsupportedAsset, Format("'{}' is not a .glb: model_check reads a binary glTF", ShownClientText(PathFilename(*source))));
                return;
            }
            const Path file = absolute ? Path(*source) : widget.GetHost().Files().ResolvePath(*source);
            if (file.Empty()) {
                call.Fail(AssetFilesControlErrors::kSourceNotFound, Format("'{}' is not a file of the app", ShownClientText(*source)));
                return;
            }
            const std::expected<Vector<uint8_t>, AssetImportError> bytes = ReadImportSource(file.View());
            if (!bytes) {
                call.Fail(ErrorCodeOf(bytes.error().code), bytes.error().message);
                return;
            }

            const std::expected<ModelReport, String> report = InspectModel({bytes->data(), bytes->size()});
            ModelCheckAnswer answer;
            answer.ok = report.has_value();
            if (report) {
                answer.model = MakeModelAnswer(*report);
            } else {
                answer.error = TextView(StringView(report.error()));
            }
            call.ReplyObject(answer);
        }

        void HandleModelLods(ControlCall& call, AssetInspectorWidget& widget) {
            constexpr StringView keys[] = {kPathKey, kLevelsKey, kRatiosKey, kScreenSizesKey, kReplaceKey};
            if (const Optional<ControlError> unknown = CheckParamNames(call.Params(), kModelLodsMethod, keys)) {
                call.Fail(*unknown);
                return;
            }
            const std::expected<String, ControlError> path = RequireParamString(call.Params(), kPathKey);
            if (!path) {
                call.Fail(path.error());
                return;
            }
            ModelLodSettings settings;
            if (const Optional<JsonView> found = FindParam(call.Params(), kLevelsKey); found && !found->IsNull()) {
                const Optional<int64_t> levels = GetParamInt(call.Params(), kLevelsKey);
                if (!levels || *levels < 0 || *levels > std::numeric_limits<uint32_t>::max()) {
                    call.Fail(kInvalidParams, Format("'{}' must be a whole number from 1 to {}", kLevelsKey, kMaxModelLodLevels));
                    return;
                }
                settings.levels = static_cast<uint32_t>(*levels);
            }
            Optional<ControlError> refused = ReadOptionalNumberList(call.Params(), kRatiosKey, settings.ratios);
            if (!refused) {
                refused = ReadOptionalNumberList(call.Params(), kScreenSizesKey, settings.screenSizes);
            }
            if (refused) {
                call.Fail(*refused);
                return;
            }
            if (const Optional<JsonView> found = FindParam(call.Params(), kReplaceKey); found && !found->IsNull()) {
                const Optional<bool> replace = GetParamBool(call.Params(), kReplaceKey);
                if (!replace) {
                    call.Fail(kInvalidParams, Format("'{}' must be true or false", kReplaceKey));
                    return;
                }
                settings.replace = *replace;
            }

            const std::expected<AssetModelLodsMade, AssetModelLodsError> made = MakeAssetModelLods(widget.GetHost().Files(), *path, settings);
            if (!made) {
                call.Fail(ErrorCodeOf(made.error().code), made.error().message);
                return;
            }
            widget.GetHost().ReloadModel(PoolString::Intern(*path));
            widget.AssetFilesChanged();

            ModelLodsAnswer answer;
            FillLevels(answer.levels, {made->levels.data(), made->levels.size()});
            answer.path = TextView(StringView(*path));
            answer.warnings.reserve(made->warnings.size());
            for (const String& warning : made->warnings) {
                answer.warnings.push_back(TextView(StringView(warning)));
            }
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterAssetFilesControl(ControlService& service, AssetInspectorWidget& widget) {
        service.RegisterHandler(kListMethod, [&widget](ControlCall& call) { HandleList(call, widget); });
        service.RegisterHandler(kImportMethod, [&service, &widget](ControlCall& call) { HandleImport(call, service, widget); });
        service.RegisterHandler(kMakeMethod, [&service, &widget](ControlCall& call) { HandleMake(call, service, widget); });
        service.RegisterHandler(kDeleteMethod, [&service, &widget](ControlCall& call) { HandleDelete(call, service, widget); });
        service.RegisterHandler(kModelCheckMethod, [&widget](ControlCall& call) { HandleModelCheck(call, widget); });
        service.RegisterHandler(kModelLodsMethod, [&widget](ControlCall& call) { HandleModelLods(call, widget); });
        service.DescribeMethod(kListMethod, {"The content files by kind, sorted by path, with the sprites of a picture's library entries; reads nothing but the file system",
                                             {{"kind", "string", false, "An AssetKind name, case ignored: Texture, Font, Sound, Model, Material, UiDocument, Node, Scene, Config, HeightMap or Other"},
                                              {"folder", "string", false, "A virtual folder such as assets/ui: every file below it"},
                                              {"name", "string", false, "A substring of the file name, case ignored"},
                                              {"limit", "integer", false, "1 to 500, default 200; total and truncated say how many matched"}},
                                             /*quiet=*/true});
        service.DescribeMethod(kImportMethod,
                               {"Copies a picture, sound, font, model or height map from this machine into the app's assets, with a sprite entry for a picture if asked; writes over a file of the "
                                "app only with `replace`; a model the engine's import refuses is unsupported_asset. A folder or `sources` imports many, each with its own result",
                                {{"source", "string", false, "The absolute path of an existing file on this machine, or of a folder whose own files are imported"},
                                 {"sources", "array", false, Format("Instead of `source`: up to {} absolute paths of files", kMaxImportBatch)},
                                 {"folder", "string", false, "Virtual: assets or assets/<part>/...; default assets/textures, fonts, sounds, models or terrain by the kind"},
                                 {"name", "string", false, "The new file's name without the extension; default the source's"},
                                 {"sprite", "string", false, "A picture only: the name of a TextureLibrary entry that shows the whole file"},
                                 {"heightMap", "boolean", false, "A 16-bit grayscale PNG with a side of 2^m + 1: written as a .r16 height map"},
                                 {"replace", "boolean", false, "Writes over the app's own file of the same path; everything that uses it follows"},
                                 {"personAgreed", "boolean", false, "The person agreed to replacing a file no agent made (needs_consent)"}}});
        service.DescribeMethod(kMakeMethod, {"Draws a simple picture (a PNG), synthesizes a simple sound (a WAV) or writes a flat height map (a .r16) into the app's assets, answered as asset_import; "
                                             "never replaces a file",
                                             {{"kind", "string", true, "circle, ring, square, rounded, triangle or star (a picture); beep, hit or coin (a sound); heightmap"},
                                              {"name", "string", true, "The new file's name without the extension"},
                                              {"folder", "string", false, "Virtual: assets or assets/<part>/...; default assets/textures, sounds or terrain by the kind"},
                                              {"sprite", "string", false, "A picture only: the name of a TextureLibrary entry that shows the whole file"},
                                              {"color", "string", false, "A picture only: #RRGGBB, #RRGGBBAA or r,g,b,a; default white"},
                                              {"size", "integer", false,
                                               Format("A picture: the side in pixels, {} to {}, default {}; a height map: the samples a side, 2^m + 1 from {} to {}, default {}", kMinMakeSize,
                                                      kMaxMakeSize, kDefaultMakeSize, kMinHeightFieldSide, kMaxHeightFieldSide, kDefaultMakeSamples)},
                                              {"pitch", "number", false, Format("A sound only: Hz, {} to {}", kMinMakePitch, kMaxMakePitch)},
                                              {"seconds", "number", false, Format("A sound only: its length, {} to {}", kMinMakeSeconds, kMaxMakeSeconds)}}});
        service.DescribeMethod(kDeleteMethod, {"Deletes a file of the app's assets for good, with no undo; refused while saved content or a script names it, while a document is unsaved, "
                                               "or for a file that is not the app's own",
                                               {{"path", "string", true, "The virtual path under assets/, as asset_list or script_list gives it"}}});
        service.DescribeMethod(kModelCheckMethod, {"What the engine's own import makes of a .glb: its counts and warnings, or the sentence that refuses it; imports and writes nothing",
                                                   {{"source", "string", true, "The absolute path of a .glb on this machine, or a virtual path of the app such as assets/models/rock.glb"}},
                                                   /*quiet=*/true});
        service.DescribeMethod(kModelLodsMethod,
                               {"Writes levels of detail into a .glb of the app's assets in place and reloads it; levels made this way are replaced or removed, others refused unless `replace`",
                                {{"path", "string", true, "The virtual path under assets/, as asset_list gives it"},
                                 {"levels", "integer", false, Format("Count with the full model, 1 to {}, default {}; 1 removes the levels", kMaxModelLodLevels, kDefaultModelLodLevels)},
                                 {"ratios", "array", false, "Triangles of each level after the first as a share of the full model's, descending; default 0.4, 0.16"},
                                 {"screenSizes", "array", false, "Per level from the full model, the share of the picture's height down to which it is drawn; default 0.25, 0.125, 0"},
                                 {"replace", "boolean", false, "Takes out levels made elsewhere, or changed since, instead of refusing the file"}}});
    }

    void UnregisterAssetFilesControl(ControlService& service) {
        service.UnregisterHandler(kListMethod);
        service.UnregisterHandler(kImportMethod);
        service.UnregisterHandler(kMakeMethod);
        service.UnregisterHandler(kDeleteMethod);
        service.UnregisterHandler(kModelCheckMethod);
        service.UnregisterHandler(kModelLodsMethod);
    }

}  // namespace BECore
