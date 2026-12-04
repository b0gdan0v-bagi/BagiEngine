#include "ContentValidateControl.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlCall.h>
#include <BECore/Control/ControlParams.h>
#include <BECore/Control/ControlService.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneValidate.h>
#include <BECore/Widgets/ContentFindings.h>
#include <BECore/Widgets/ContentReferences.h>
#include <BECore/Widgets/ContentValidateAnswers.h>
#include <BECore/Widgets/EditorDocumentRows.h>
#include <Generated/ContentValidateAnswers.gen.hpp>

namespace BECore {

    namespace {

        constexpr StringView kCookParam = "cook";

        /// What a check of the request reads; what is missing is a finding, so that an answer without errors does not claim more than was checked
        SceneCheckSources MakeCheckSources(ContentValidateSources& sources, ContentFindings& findings) {
            SceneCheckSources check;
            check.configs = sources.configs ? sources.configs() : nullptr;
            if (check.configs != nullptr) {
                check.references.files = &check.configs->GetFileSystem();
            } else {
                findings.AddUnchecked("there is no config manager: no file was checked");
            }
            check.references.library = sources.library ? sources.library() : nullptr;
            if (check.references.library == nullptr) {
                findings.AddUnchecked("there is no TextureLibrary: no sprite name was checked");
            }
            if (sources.fallbackOutput) {
                check.fallbackOutput = sources.fallbackOutput();
            }
            return check;
        }

        /// The param `cook`, false without it. Any other member is refused: a misspelled one must not pass for a check that was asked for
        std::expected<bool, ControlError> ReadCookParam(JsonView params) {
            for (const JsonMember& member : params.Members()) {
                if (!member.key.TextEquals(kCookParam)) {
                    return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("content_validate takes the param '{}' alone", kCookParam)));
                }
            }
            const Optional<JsonView> cook = FindParam(params, kCookParam);
            if (!cook) {
                return false;
            }
            const Optional<bool> value = cook->AsBool();
            if (!value) {
                return std::unexpected(MakeControlError(ControlErrors::kInvalidParams, Format("'{}' has to be a boolean", kCookParam)));
            }
            return *value;
        }

        void HandleContentValidate(ControlCall& call, ContentValidateSources& sources) {
            const auto cook = ReadCookParam(call.Params());
            if (!cook) {
                call.Fail(cook.error());
                return;
            }
            Scene* const scene = sources.activeScene ? sources.activeScene() : nullptr;
            if (scene == nullptr) {
                call.Fail(SceneControlErrors::kNoScene, "there is no active scene");
                return;
            }
            ContentFindings findings;
            SceneCheckSources check = MakeCheckSources(sources, findings);
            check.cook = *cook;
            ValidateSceneContent(*scene, check, findings);

            ContentValidateAnswer answer;
            answer.document = MakeDocumentRow(EditorDocumentKind::Scene, scene->GetName().ToStringView(), false).id;
            answer.errors = findings.GetErrorCount();
            answer.warnings = findings.GetWarningCount();
            answer.ok = answer.errors == 0;
            answer.truncated = findings.IsTruncated();
            answer.findings = findings.TakeKept();
            call.ReplyObject(answer);
        }

    }  // namespace

    void RegisterContentValidateControl(ControlService& service, ContentValidateSources sources) {
        service.RegisterHandler("content_validate", [held = eastl::move(sources)](ControlCall& call) mutable { HandleContentValidate(call, held); });
        service.DescribeMethod("content_validate", {"Checks the content of the active scene and writes nothing: broken references, what its file loses at a load or a save, what a load of the save "
                                                    "would not give back, the layout of its canvases",
                                                    {{"cook", "boolean", false, "Also cooks in memory the form a save writes; false without it"}},
                                                    /*quiet=*/true});
    }

}  // namespace BECore
