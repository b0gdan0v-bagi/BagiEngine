#include "ContentValidateControl.h"

#include <BECore/Config/ConfigManager.h>
#include <BECore/Control/ControlCall.h>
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

        /// What the references of a request are checked against; what is missing is a finding, so that an answer without errors does not claim more than was checked
        ContentReferenceSources MakeReferenceSources(ContentValidateSources& sources, ContentFindings& findings) {
            ContentReferenceSources references;
            if (const ConfigManager* const configs = sources.configs ? sources.configs() : nullptr) {
                references.files = &configs->GetFileSystem();
            } else {
                findings.AddUnchecked("there is no config manager: no file was checked");
            }
            references.library = sources.library ? sources.library() : nullptr;
            if (references.library == nullptr) {
                findings.AddUnchecked("there is no TextureLibrary: no sprite name was checked");
            }
            return references;
        }

        void HandleContentValidate(ControlCall& call, ContentValidateSources& sources) {
            if (call.Params().Size() != 0) {
                call.Fail(ControlErrors::kInvalidParams, "content_validate takes no params");
                return;
            }
            Scene* const scene = sources.activeScene ? sources.activeScene() : nullptr;
            if (scene == nullptr) {
                call.Fail(SceneControlErrors::kNoScene, "there is no active scene");
                return;
            }
            ContentFindings findings;
            ValidateSceneContent(*scene, MakeReferenceSources(sources, findings), findings);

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
        service.DescribeMethod("content_validate", {"Checks the content of the active scene and writes nothing: broken references of its authored nodes", {}, true});
    }

}  // namespace BECore
