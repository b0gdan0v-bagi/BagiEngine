/*
 * Step 5 to 6: `enabled` on a scene component means "the component sleeps". Up to version 5 the engine ignored the attribute there (the component ran, and a Save
 * dropped it).
 *
 *     <component type="QuadRendererComponent" enabled="false"/>
 * becomes
 *     <component type="QuadRendererComponent"/>
 *
 * It matches a `component` in the `components` of a `node` (an inline node, a node of `<children>`, a node file, an override of a `<node ref>`) whose `enabled` is
 * not exactly `true` or `1`, which is what the loader reads as false. On a component of the engine (`kEngineComponents`) the attribute is removed, so the component
 * goes on running. A true value stays. The components of a UI `element` are not matched: there `enabled="false"` has always dropped the component at load.
 *
 * Refused, with the reason (the file stays as it was): such an attribute on any other type. The class is the game's, and it may have a field of its own serialized
 * as `enabled`, which the step cannot see.
 */

#include <BECore/Migrate/MigrationStep.h>
#include <BECore/Migrate/Steps/StepFunctions.h>
#include <BECore/Migrate/XmlTextDocument.h>

namespace BECore::Migrate {

    namespace {

        /// The classes of the engine that a node could hold when the attribute got its meaning; none had a field serialized as
        /// `enabled`. A class added later needs no row: no file of version 5 means anything by its name
        constexpr StringView kEngineComponents[] = {
            "AudioSourceComponent",
            "ChangeToRandomColorDebugComponent",
            "ClickableComponent",
            "ClipRectComponent",
            "ParticleEmitterComponent",
            "PointerTargetComponent",
            "QuadRendererComponent",
            "RenderProbeComponent",
            "RmlUiDocumentComponent",
            "SpriteRendererComponent",
            "TextComponent",
            "TransformComponent",
            "UICanvasComponent",
        };

        bool IsSleepingSceneComponent(const XmlTextElement& element) {
            const XmlTextElement* components = element.Parent();
            if (StringView(element.Name()) != "component" || components == nullptr || StringView(components->Name()) != "components") {
                return false;
            }
            const XmlTextElement* node = components->Parent();
            if (node == nullptr || StringView(node->Name()) != "node") {
                return false;
            }
            const Optional<String> enabled = element.Get("enabled");
            return enabled && StringView(*enabled) != "true" && StringView(*enabled) != "1";
        }

    }  // namespace

    void MigrateComponentEnabled(XmlTextDocument& document, MigrationContext& context) {
        for (XmlTextElement* component : document.Root().FindAll(&IsSleepingSceneComponent)) {
            const String kind = component->Get("type").value_or(String{});
            const String written = Format("enabled=\"{}\"", component->Get("enabled").value_or(String{}));
            if (std::find(std::begin(kEngineComponents), std::end(kEngineComponents), StringView(kind)) != std::end(kEngineComponents)) {
                component->Remove("enabled");
                context.Report(component, Format("{}: removed {}, which the engine ignored", kind, written));
                continue;
            }
            context.Fail(component,
                         Format("component \"{}\" has {}: the engine ignored it, from version 6 it puts the component to sleep, and the step cannot know whether this class has a field of "
                                "its own called `enabled`. If it has one, rename the field in the code and the attribute here. If not, delete the attribute (the component goes on running as before); "
                                "to have it sleep, add it again after the migration",
                                kind, written));
        }
    }

}  // namespace BECore::Migrate
