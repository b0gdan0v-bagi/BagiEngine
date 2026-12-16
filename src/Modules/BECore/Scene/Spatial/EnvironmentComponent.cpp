#include "EnvironmentComponent.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Render3D/EnvironmentTexture.h>
#include <BECore/Scene/ComponentProblems.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/Spatial/SceneSpatialSystem.h>
#include <Generated/EnvironmentComponent.gen.hpp>

namespace BECore {

    namespace {

        /// False for a negative value, NaN and infinity: negated, so that a NaN is reported too
        bool IsFiniteAndNotNegative(float value) {
            return value >= 0.0f && std::isfinite(value);
        }

        void RequireNotNegative(float value, StringView field, StringView what, ComponentProblems& problems) {
            if (!IsFiniteAndNotNegative(value)) {
                problems.Add(ContentSeverity::Error, field, "{} must be a number from 0 up"_format(what));
            }
        }

    }  // namespace

    void EnvironmentComponent::OnAttached() {
        if (Scene* const scene = GetNode().TryGetScene()) {
            _system = &scene->GetOrMakeSystem<SceneSpatialSystem>();
            _system->AddEnvironment(*this, {});
        }
    }

    void EnvironmentComponent::OnDetached() {
        if (_system != nullptr) {
            _system->RemoveEnvironment(*this, {});
            _system = nullptr;
        }
    }

    void EnvironmentComponent::ReportProblems(const SceneNode& /*node*/, ComponentProblems& problems) const {
        RequireNotNegative(_intensity, "intensity", "the intensity", problems);
        RequireNotNegative(_skyIntensity, "skyIntensity", "the sky's intensity", problems);
        RequireNotNegative(_fogDensity, "fogDensity", "the fog's density", problems);
        // Where the check has no file system nothing is looked up; a stale file is the cook's to report, the loader never reads the source
        const FileSystem* const files = problems.GetFiles();
        if (_environment.Empty() || files == nullptr) {
            return;
        }
        const String cookedPath = CookedEnvironmentPath(_environment.ToStringView());
        const Path realPath = files->ResolvePath(cookedPath);
        if (realPath.Empty()) {
            problems.Add(ContentSeverity::Error, "environment", "not cooked: run BagiTextureCook on the content roots ('{}' is missing)"_format(cookedPath));
            return;
        }
        const std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(realPath, kMaxEnvironmentFileBytes);
        if (!bytes || !HasEnvironmentSourceKey({bytes->data(), bytes->size()})) {
            problems.Add(ContentSeverity::Error, "environment", "not cooked: '{}' is not a file of the cook: run BagiTextureCook on the content roots"_format(cookedPath));
        }
    }

    Fog3D EnvironmentComponent::MakeFog() const {
        return {.color = _fogColor, .density = _fogEnabled ? _fogDensity : 0.0f, .heightFalloff = _fogHeightFalloff, .baseHeight = _fogBaseHeight, .startDistance = _fogStartDistance};
    }

}  // namespace BECore
