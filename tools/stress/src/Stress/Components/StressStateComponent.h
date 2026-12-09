#pragma once

#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Types/Types.h>
#include <Stress/StressContext.h>
#include <Stress/StressSettings.h>
#include <cstdint>

namespace BECore::Stress {

    /**
     * @brief The stress state of a scene of a game that is not BagiStress: the context the stress components of this scene use
     *
     * Put on a node of a scene named as a stress scene (`StressSprites`, ...; StressNames.h): the kind of scene comes from that name, so no field can
     * disagree with it. A scene of another name logs one error and registers nothing, so its stress components do nothing; the one exception is `StressRmlUi` in a build
     * without the RmlUi host, which is a stress scene of the shared scene file that the build cannot show: it registers nothing and logs nothing. The context is made from
     * the default settings (no command line, no page address) with the fields `count` and `language`; a later write of either, by name or in the
     * inspector, goes into the state, and an equal value moves no version. A second component in one scene is an error and the first one stays.
     * FindStressContext() prefers the active StressGame's context, so under BagiStress this component is never used.
     */
    class StressStateComponent : public IComponent {
        BE_CLASS(StressStateComponent, CATEGORY = logic)
    public:
        StressStateComponent() = default;
        ~StressStateComponent() override = default;
        bool HasOnDraw() const override {
            return false;
        }

        void OnAttached() override;
        void OnDetached() override;
        void OnPropertyWritten(StringView field) override;
        /// The inspector's generic editor writes the fields past the setters
        bool WantsInspectorWrites() const override {
            return true;
        }

        // The generator reads the range as numbers: the upper end is kMaxCount
        BE_REFLECT_FIELD BE_FIELD_ATTRS(range(1, 4000000), tooltip("How many objects the scene shows")) uint32_t _count = kDefaultCount;
        BE_REFLECT_FIELD BE_FIELD_ATTRS(tooltip("The language of the texts of the scene `StressUi`")) StressLanguage _language = StressLanguage::En;

        /// Writes `count` as the inspector does, in 1..kMaxCount: the field and the state agree. For a game that is active (a field the scene file holds is not written otherwise: Games/CLAUDE.md,
        /// "GameManager")
        void SetCount(uint32_t count);

        /// The context this scene registered; null while there is none (a scene that is not a stress one, or a second component)
        StressContext* GetContext() {
            return _context ? &*_context : nullptr;
        }

    private:
        Optional<StressContext> _context;
        StressSceneSystem* _system = nullptr;  // set only while this component's context is the one registered in it
    };

}  // namespace BECore::Stress
