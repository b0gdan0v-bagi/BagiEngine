#pragma once

#include <BECore/FileSystem/FileSystem.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/Components/ParticleEmitterComponent.h>
#include <Widgets/ParticleEditor/ParticleEditorModel.h>

namespace BECore::Tests {

    /// The Particle Editor's model over the file system of a test: the widget makes its models itself, and a save would write the game file of the source tree
    class ParticleEditorTestModel : public ParticleEditorModel {
        BE_CLASS(ParticleEditorTestModel)
    public:
        ParticleEditorTestModel() {
            // Null outside the asset test: the type registry's tests make every creatable type
            if (files != nullptr) {
                SetFileSystem(*files);
                made = this;
            }
        }

        /// What the panel's input holds
        [[nodiscard]] ParticleEditorView& View() {
            return *static_cast<ParticleEditorView*>(GetObject().Address());
        }

        inline static const FileSystem* files = nullptr;
        /// The last model made over `files`
        inline static ParticleEditorTestModel* made = nullptr;
    };

}  // namespace BECore::Tests
