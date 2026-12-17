#include "ContentValidateControl.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Widgets/ContentDocuments.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentReferences.h>
#include <BECore/Widgets/ContentValidateAnswers.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/ContentValidateAnswers.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kCookParam = "cook";
        constexpr StringView kDocumentParam = "document";

        /// What a check of the request reads; what is missing is a finding, so that an answer without errors does not claim more than was checked
        ContentCheckSources MakeCheckSources(ConfigManager* configs, const TextureLibrary* library, Optional<Vec2> fallbackOutput, ContentFindings& findings) {
            ContentCheckSources check;
            check.configs = configs;
            if (check.configs != nullptr) {
                check.references.files = &check.configs->GetFileSystem();
            } else {
                findings.AddUnchecked("there is no config manager: no file was checked");
            }
            check.references.library = library;
            if (check.references.library == nullptr) {
                findings.AddUnchecked("there is no TextureLibrary: no sprite name was checked");
            }
            check.fallbackOutput = fallbackOutput;
            return check;
        }

        ContentCheckSources MakeCheckSources(ContentValidateSources& sources, ContentFindings& findings) {
            return MakeCheckSources(sources.configs ? sources.configs() : nullptr, sources.library ? sources.library() : nullptr, sources.fallbackOutput ? sources.fallbackOutput() : std::nullopt,
                                    findings);
        }

        struct ValidateParams {
            /// Client text; empty: the active scene
            Optional<String> document;
            bool cook = false;
        };

        /// Any member but the two is refused: a misspelled one must not pass for a check that was asked for
        std::expected<ValidateParams, ControlError> ReadValidateParams(JsonView params) {
            for (const JsonMember& member : params.Members()) {
                if (!member.key.TextEquals(kCookParam) && !member.key.TextEquals(kDocumentParam)) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("content_validate takes the params '{}' and '{}' alone", kDocumentParam, kCookParam)));
                }
            }
            ValidateParams read;
            if (const Optional<JsonView> cook = FindParam(params, kCookParam)) {
                const Optional<bool> value = cook->AsBool();
                if (!value) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be a boolean", kCookParam)));
                }
                read.cook = *value;
            }
            if (FindParam(params, kDocumentParam)) {
                std::expected<String, ControlError> document = RequireParamString(params, kDocumentParam);
                if (!document) {
                    return std::unexpected(std::move(document.error()));
                }
                read.document = std::move(*document);
            }
            return read;
        }

        void Reply(ControlCall& call, String document, ContentFindings& findings) {
            ContentValidateAnswer answer;
            answer.document = std::move(document);
            answer.errors = findings.GetErrorCount();
            answer.warnings = findings.GetWarningCount();
            answer.ok = answer.errors == 0;
            answer.truncated = findings.IsTruncated();
            answer.findings = findings.TakeKept();
            call.ReplyObject(answer);
        }

        /// The open document of the id @p id, as the `doc_*` methods find it
        std::expected<ContentDocument*, ControlError> RequireDocument(ContentValidateSources& sources, StringView id) {
            if (const auto runs = RequireEditorRuns(sources.editorRuns); !runs) {
                return std::unexpected(runs.error());
            }
            if (sources.documents == nullptr || sources.panels == nullptr) {
                return std::unexpected(MakeControlError(ContentDocumentErrors::kUnknownDocument, "this program has no documents"));
            }
            return RequireOpenDocument(*sources.documents, *sources.panels, id);
        }

        /// The library document belongs to a panel, and what it edits is the TextureLibrary the check reads, so it is checked here
        void CheckSpriteLibrary(const ContentCheckSources& check, ContentFindings& findings) {
            if (check.cook) {
                findings.AddUnchecked("the sprite library is not cooked in a running program: `<exe> --cook` does that");
            }
            // What is missing is reported already
            if (check.references.library == nullptr || check.references.files == nullptr) {
                return;
            }
            FindMissingSpriteFiles(*check.references.library, *check.references.files, [&findings](StringView field, StringView message) {
                ContentFinding finding;
                finding.field = String(field);
                finding.message = String(message);
                findings.Add(eastl::move(finding));
            });
        }

        void CheckOpenDocument(ControlCall& call, ContentValidateSources& sources, String id, bool cook) {
            const std::expected<ContentDocument*, ControlError> document = RequireDocument(sources, id);
            if (!document) {
                call.Fail(document.error());
                return;
            }
            ContentFindings findings;
            ContentCheckSources check = MakeCheckSources(sources, findings);
            check.cook = cook;
            if ((*document)->GetInfo().kind == EditorDocumentKind::Library) {
                CheckSpriteLibrary(check, findings);
            } else if (const auto checked = (*document)->Validate(check, findings); !checked) {
                call.Fail(checked.error());
                return;
            }
            Reply(call, std::move(id), findings);
        }

        void CheckActiveScene(ControlCall& call, ContentValidateSources& sources, bool cook) {
            Scene* const scene = sources.activeScene ? sources.activeScene() : nullptr;
            if (scene == nullptr) {
                call.Fail(SceneControlErrors::kNoScene, "there is no active scene");
                return;
            }
            ContentFindings findings;
            ContentCheckSources check = MakeCheckSources(sources, findings);
            check.cook = cook;
            ValidateSceneContent(*scene, check, findings);
            Reply(call, MakeDocumentRow(EditorDocumentKind::Scene, scene->GetName().ToStringView(), false).id, findings);
        }

        void HandleContentValidate(ControlCall& call, ContentValidateSources& sources) {
            std::expected<ValidateParams, ControlError> params = ReadValidateParams(call.Params());
            if (!params) {
                call.Fail(params.error());
                return;
            }
            if (params->document) {
                CheckOpenDocument(call, sources, std::move(*params->document), params->cook);
            } else {
                CheckActiveScene(call, sources, params->cook);
            }
        }

    }  // namespace

    SceneSaveProblems CountSceneProblems(Scene& scene, ConfigManager* configs, const TextureLibrary* library, Optional<Vec2> fallbackOutput) {
        ContentFindings findings;
        const ContentCheckSources check = MakeCheckSources(configs, library, fallbackOutput, findings);
        ValidateSceneContent(scene, check, findings);
        SceneSaveProblems counts;
        counts.errors = findings.GetErrorCount();
        counts.warnings = findings.GetWarningCount();
        return counts;
    }

    void RegisterContentValidateControl(ControlService& service, ContentValidateSources sources) {
        service.RegisterHandler("content_validate", [held = eastl::move(sources)](ControlCall& call) mutable { HandleContentValidate(call, held); });
        service.DescribeMethod("content_validate", {"Checks the content of the active scene, or of an open document, and writes nothing: broken references, what a file loses at a load or a "
                                                    "save, what a load of a saved scene would not give back, the layout of its canvases",
                                                    {{"document", "string", false, "Only in the editor: the id of an open document, as doc_open answers it; without it the active scene"},
                                                     {"cook", "boolean", false, "Also cooks in memory the form a save writes; false without it"}},
                                                    /*quiet=*/true});
    }

}  // namespace BECore
