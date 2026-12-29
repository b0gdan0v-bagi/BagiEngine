#pragma once

#include <BECore/Config/ContentVersion.h>
#include <BECore/Config/StringXmlWriter.h>
#include <BECore/Format/Format.h>
#include <BECore/RefCounted/New.h>
#include <BECore/Reflection/ClassMeta.h>
#include <BECore/Reflection/XmlDeserializer.h>
#include <BECore/Reflection/XmlSerializer.h>
#include <BECore/Scene/Components/TransformComponent.h>
#include <BECore/Scene/IComponent.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeInstance.h>
#include <BECore/Types/Types.h>
#include <gtest/gtest.h>
#include <pugixml.hpp>

namespace BECore::Tests {

    /// The scenes of the document @p reader has loaded, read as the app reads a scene config, with every load finding an error that fails
    /// the case. Never null, so a caller that cannot stop dereferences nothing; Initialize() is the caller's
    [[nodiscard]] inline IntrusivePtr<SceneManager> LoadTestScenes(XmlDeserializer& reader) {
        reader.SetDiagnostics(DiagnosticsMode::Error);
        // The root's contentVersion is for the loader, not for the reflected SceneManager
        reader.NoteKnownKey(kContentVersionAttribute);
        auto manager = New<SceneManager>();
        manager->Deserialize(reader);
        reader.FinishLoad();
        if (reader.HasErrors()) {
            String findings;
            for (const DeserializeError& error : reader.GetErrors()) {
                findings.append(Format("\n  {} (line {}): {}", error.path, error.line, error.errorMessage).c_str());
            }
            ADD_FAILURE() << "the scene loads with findings:" << findings.c_str();
        }
        return manager;
    }

    /// The same of the XML text @p xml
    [[nodiscard]] inline IntrusivePtr<SceneManager> LoadTestScenes(StringView xml) {
        XmlDeserializer reader;
        if (!reader.LoadFromString(xml)) {
            ADD_FAILURE() << "the scene does not parse";
            return New<SceneManager>();
        }
        return LoadTestScenes(reader);
    }

    /// Writes the x of @p transform alone, as a typed x does
    inline void MoveToX(TransformComponent& transform, float x) {
        transform.SetPosition2D({x, transform.GetPosition2D().y});
    }

    /// Writes the y of @p transform alone
    inline void MoveToY(TransformComponent& transform, float y) {
        transform.SetPosition2D({transform.GetPosition2D().x, y});
    }

    /// The x of the corner of the box of @p node in the scene, zero for no node and for one without a transform
    [[nodiscard]] inline float SceneXOf(const SceneNode* node) {
        const TransformComponent* const transform = node != nullptr ? node->FindTransform() : nullptr;
        return transform != nullptr ? transform->GetWorldPlacement().corner.x : 0.0f;
    }

    /// The names of the tree below @p root, depth first, each followed by one dot per level ("A B B1. B1a.. B2. C")
    [[nodiscard]] inline String TreeOf(const SceneNode& root) {
        String out;
        const auto append = [&out](const auto& self, const SceneNode& node, size_t depth) -> void {
            for (const auto& child : node.GetChildren()) {
                if (!out.empty()) {
                    out.append(" ");
                }
                out.append(child->GetName().CStr());
                out.append(depth, '.');
                self(self, *child, depth + 1);
            }
        };
        append(append, root, 0);
        return out;
    }

    /// The first node called @p name below @p from (depth first, @p from itself not included), or null; const when @p from is
    template <typename TNode>
    [[nodiscard]] TNode* FindNodeBelow(TNode& from, StringView name) {
        for (const auto& child : from.GetChildren()) {
            if (child->GetName().ToStringView() == name) {
                return child.Get();
            }
            if (TNode* found = FindNodeBelow<TNode>(*child, name)) {
                return found;
            }
        }
        return nullptr;
    }

    /// @p node printed on one line, no indentation: for comparing an element with the text it should have
    [[nodiscard]] inline String XmlText(const pugi::xml_node& node) {
        StringXmlWriter writer;
        node.print(writer, "", pugi::format_raw);
        return eastl::move(writer.text);
    }

    /// @p node printed as a file is saved, two spaces per level: for comparing whole documents and for readable failures
    [[nodiscard]] inline String XmlTextIndented(const pugi::xml_node& node) {
        StringXmlWriter writer;
        node.print(writer, "  ", pugi::format_indent);
        return eastl::move(writer.text);
    }

    /// The components of @p node as text, in order: "<type>:<the serialized element on one line>"
    [[nodiscard]] inline Vector<String> ComponentTexts(const SceneNode& node) {
        Vector<String> texts;
        for (const auto& component : node.GetComponents()) {
            XmlSerializer serializer;
            component->Serialize(serializer);
            texts.push_back(Format("{}:{}", component->GetTypeMeta().typeName, XmlText(serializer.GetRootNode())));
        }
        return texts;
    }

    /// Every authored node below @p root with all its fields: what a save writes, and the fields it leaves out
    [[nodiscard]] inline String AuthoredNodesText(const SceneNode& root) {
        pugi::xml_document document;
        pugi::xml_node nodes = document.append_child("nodes");
        for (const auto& child : root.GetChildren()) {
            if (!child->IsGenerated()) {
                AppendNodeElement(nodes, *child, NodeWriteOptions{.skipGenerated = true, .keepUnsavedFields = true});
            }
        }
        return XmlText(nodes);
    }

    /// The attributes of the scene `Main` that give it the view of a 800 x 600 window
    inline constexpr StringView kMainSceneView800x600 = R"(viewWidth="800" viewHeight="600")";

    /// A SceneConfig text with one scene, `Main`, holding @p nodesXml; @p sceneAttributes go into its `<scene>` element
    [[nodiscard]] inline String SceneConfigText(StringView nodesXml, StringView sceneAttributes = {}) {
        return Format(R"(<SceneManager><scenes><scene type="Scene" name="Main"{}{}><nodes>{}</nodes></scene></scenes></SceneManager>)", sceneAttributes.empty() ? "" : " ", sceneAttributes, nodesXml);
    }

}  // namespace BECore::Tests
