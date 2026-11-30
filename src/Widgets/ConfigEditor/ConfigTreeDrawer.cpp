#include "ConfigTreeDrawer.h"

#include <BECore/Memory/ArenaAllocator.h>
#include <EASTL/algorithm.h>
#include <Widgets/ConfigEditor/ConfigEditCommands.h>
#include <Widgets/ConfigEditor/StagedChanges.h>
#include <Widgets/ImGuiTheme.h>
#include <imgui.h>

namespace BECore {

    namespace {
        // Room for a path of a few levels, so a key is built in one block of the scratch arena
        constexpr size_t kPathReserve = 128;

        /// A comment before the first element must not turn a branch into a leaf
        bool HasElementChild(pugi::xml_node node) {
            for (pugi::xml_node child = node.first_child(); child; child = child.next_sibling()) {
                if (child.type() == pugi::node_element) {
                    return true;
                }
            }
            return false;
        }
    }  // namespace

    const char* ConfigTreeDrawer::InputValue(StringView key, StringView value) {
        auto it = _textBuffers.find(key);
        if (it == _textBuffers.end()) {
            it = _textBuffers.emplace(String(key), TextBuffer{}).first;
            eastl::copy_n(value.data(), eastl::min(value.size(), kTextBufferSize - 1), it->second.data());
        }
        // The key scopes the fixed label, so no label is formatted per frame
        ImGui::PushID(key.data(), key.data() + key.size());
        ImGui::SetNextItemWidth(-1.0f);
        const bool entered = ImGui::InputText("##value", it->second.data(), it->second.size(), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopID();
        return entered ? it->second.data() : nullptr;
    }

    void ConfigTreeDrawer::Forget(StringView key) {
        if (const auto it = _textBuffers.find(key); it != _textBuffers.end()) {
            _textBuffers.erase(it);
        }
    }

    ConfigTextAddress ConfigTreeDrawer::AddressOf(StringView attribute, size_t textIndex) const {
        return {_path, String(attribute.data(), attribute.size()), textIndex};
    }

    void ConfigTreeDrawer::Draw(const XmlNode& root, const StagedChanges& staged, Confirm confirm) {
        const ScratchScope scratch;
        ArenaString rootPath;
        rootPath.reserve(kPathReserve);
        rootPath.append(root.Name().data(), root.Name().size());
        _path.clear();
        RenderXmlNode(root.GetPugiNode(), rootPath, staged, confirm);
    }

    void ConfigTreeDrawer::RenderXmlNode(pugi::xml_node node, const ArenaString& nodePath, const StagedChanges& staged, Confirm confirm) {
        if (node.type() != pugi::node_element) {
            return;
        }

        const StringView path(nodePath.data(), nodePath.size());
        const bool hasChildren = HasElementChild(node);
        const bool hasAttributes = static_cast<bool>(node.first_attribute());

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen;
        if (!hasChildren) {
            flags |= ImGuiTreeNodeFlags_Leaf;
        }

        const bool nodeOpen = ImGui::TreeNodeEx(nodePath.c_str(), flags, "%s", node.name());

        if (nodeOpen) {
            if (hasAttributes) {
                ImGui::Indent(8.0f);
                if (ImGui::BeginTable("##attrs", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings)) {
                    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 150.0f);
                    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);

                    for (auto attr = node.first_attribute(); attr; attr = attr.next_attribute()) {
                        ImGui::TableNextRow();

                        const ScratchScope attrScope;
                        ArenaString attrKey;
                        attrKey.reserve(kPathReserve);
                        attrKey.append(path.data(), path.size());
                        StagedChanges::AppendAttributeKey(attrKey, attr.name());
                        const StringView attrKeyView(attrKey.data(), attrKey.size());
                        const bool isStaged = staged.Has(attrKeyView);

                        ImGui::TableSetColumnIndex(0);
                        if (isStaged) {
                            ImGui::TextColored(GetImGuiPalette().warning, "%s*", attr.name());
                        } else {
                            ImGui::TextUnformatted(attr.name());
                        }

                        ImGui::TableSetColumnIndex(1);

                        const String* stagedPtr = staged.Get(attrKeyView);
                        const StringView currentValue = stagedPtr ? StringView{*stagedPtr} : StringView{attr.value()};
                        if (const char* entered = InputValue(attrKeyView, currentValue)) {
                            confirm(AddressOf(attr.name(), 0), entered);
                        }
                    }
                    ImGui::EndTable();
                }
                ImGui::Unindent(8.0f);
            }

            size_t childIndex = 0;
            size_t textIndex = 0;
            for (auto child = node.first_child(); child; child = child.next_sibling()) {
                if (child.type() == pugi::node_element) {
                    const ScratchScope childScope;
                    ArenaString childPath;
                    childPath.reserve(kPathReserve);
                    childPath.append(path.data(), path.size());
                    StagedChanges::AppendChildPath(childPath, child.name(), childIndex);
                    _path.push_back(static_cast<uint32_t>(childIndex));
                    RenderXmlNode(child, childPath, staged, confirm);
                    _path.pop_back();
                    ++childIndex;
                } else if (child.type() == pugi::node_pcdata) {
                    const ScratchScope textScope;
                    ArenaString textKeyString;
                    textKeyString.reserve(kPathReserve);
                    textKeyString.append(path.data(), path.size());
                    StagedChanges::AppendTextKey(textKeyString, textIndex);
                    const StringView textKey(textKeyString.data(), textKeyString.size());
                    const String* stagedPtr = staged.Get(textKey);
                    const StringView currentValue = stagedPtr ? StringView{*stagedPtr} : StringView{child.value()};
                    if (const char* entered = InputValue(textKey, currentValue)) {
                        confirm(AddressOf({}, textIndex), entered);
                    }
                    ++textIndex;
                }
            }

            ImGui::TreePop();
        }
    }

}  // namespace BECore
