#include "EnvironmentComponent.h"

#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Renderer/Environment/EnvironmentFile.h>
#include <BECore/Renderer/Environment/EnvironmentPair.h>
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

        /// The bytes of the cooked file of the image @p source, as far as the cook's own header goes (a stale file is the cook's to report, the
        /// loader never reads the source). Nothing, with a problem of @p field, when there is no such file
        Optional<Vector<uint8_t>> ReadCooked(const FileSystem& files, PoolString source, StringView field, ComponentProblems& problems) {
            const String cookedPath = CookedEnvironmentPath(source.ToStringView());
            const Path realPath = files.ResolvePath(cookedPath);
            if (realPath.Empty()) {
                problems.Add(ContentSeverity::Error, field, "not cooked: run BagiTextureCook on the content roots ('{}' is missing)"_format(cookedPath));
                return {};
            }
            std::expected<Vector<uint8_t>, String> bytes = ReadFileBytes(realPath, kMaxEnvironmentFileBytes);
            if (!bytes || !HasEnvironmentSourceKey({bytes->data(), bytes->size()})) {
                problems.Add(ContentSeverity::Error, field, "not cooked: '{}' is not a file of the cook: run BagiTextureCook on the content roots"_format(cookedPath));
                return {};
            }
            return std::move(*bytes);
        }

        /// A file the reader refuses says nothing about its size, so nothing is reported for it here
        void RequirePair(const Vector<uint8_t>& first, const Vector<uint8_t>& second, PoolString firstPath, PoolString secondPath, ComponentProblems& problems) {
            const std::expected<EnvironmentData, String> firstData = ReadEnvironmentFile({first.data(), first.size()});
            const std::expected<EnvironmentData, String> secondData = ReadEnvironmentFile({second.data(), second.size()});
            if (!firstData || !secondData) {
                return;
            }
            if (const std::expected<void, String> paired = CheckEnvironmentPair(*firstData, *secondData); !paired) {
                problems.Add(ContentSeverity::Error, "blendEnvironment", "'{}' cannot be blended with '{}': {}"_format(secondPath.ToStringView(), firstPath.ToStringView(), paired.error()));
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
        if (_environment.Empty() && !_blendEnvironment.Empty()) {
            problems.Add(ContentSeverity::Warning, "blendEnvironment", "not drawn: environment, the first sky of the blend, is empty");
        }
        // Where the check has no file system nothing is looked up
        const FileSystem* const files = problems.GetFiles();
        if (_environment.Empty() || files == nullptr) {
            return;
        }
        const Optional<Vector<uint8_t>> first = ReadCooked(*files, _environment, "environment", problems);
        if (_blendEnvironment.Empty()) {
            return;
        }
        const Optional<Vector<uint8_t>> second = ReadCooked(*files, _blendEnvironment, "blendEnvironment", problems);
        if (first && second) {
            RequirePair(*first, *second, _environment, _blendEnvironment, problems);
        }
    }

    Fog3D EnvironmentComponent::MakeFog() const {
        return {.color = _fogColor, .density = _fogEnabled ? _fogDensity : 0.0f, .heightFalloff = _fogHeightFalloff, .baseHeight = _fogBaseHeight, .startDistance = _fogStartDistance};
    }

}  // namespace BECore
