#include "UINodeFileSession.h"

#include <BECore/Edit/DrawWriteLedger.h>
#include <BECore/File/File.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Scene/SceneNodeFiles.h>
#include <BECore/UI/UICanvasComponent.h>
#include <BECore/UI/UIElement.h>

namespace BECore {

    namespace {

        Path NodeFilePath(const FileSystem& fileSystem, StringView ref) {
            const String virtualPath = Format("{}/{}{}", kNodeFilesMountPoint, ref, kNodeFileExtension);
            return fileSystem.ResolvePath(virtualPath);
        }

        /// The path from @p from down to @p target in @p path, which is empty when it is not below
        bool FindPathBelow(const UIElement& from, const UIElement& target, UIElementPath& path) {
            for (uint32_t i = 0; i < from.children.size(); ++i) {
                path.push_back(i);
                if (from.children[i].Get() == &target || FindPathBelow(*from.children[i], target, path)) {
                    return true;
                }
                path.pop_back();
            }
            return false;
        }

        Vector<UICanvasComponent*> CanvasesOf(const SceneNode& node) {
            Vector<UICanvasComponent*> canvases;
            for (const auto& component : node.GetComponents()) {
                if (UICanvasComponent* const canvas = component->Cast<UICanvasComponent>()) {
                    canvases.push_back(canvas);
                }
            }
            return canvases;
        }

    }  // namespace

    void UINodeFileSession::Note(IntrusivePtr<UIElement> element) {
        if (element && eastl::find(_elements.begin(), _elements.end(), element) == _elements.end()) {
            _elements.push_back(eastl::move(element));
        }
    }

    UINodeFileSession::Status UINodeFileSession::StatusFor(Scene& scene, const SceneNode& node) const {
        Status status;
        status.ref = node.GetSourceRef();
        if (status.ref.Empty()) {
            return status;
        }
        status.instances = CountNodeInstances(scene, status.ref);
        if (IsInsideNodeInstance(node)) {
            status.target = UINodeFileTarget::Nested;
        } else {
            status.target = status.instances > 1 ? UINodeFileTarget::Shared : UINodeFileTarget::File;
        }
        status.elements = CountEditedElements(node, Span<const IntrusivePtr<UIElement>>(_elements.data(), _elements.size()));
        return status;
    }

    Vector<PoolString> UINodeFileSession::PendingFiles(Scene& scene) const {
        return NodeFilesToPatch(scene, Span<const IntrusivePtr<UIElement>>(_elements.data(), _elements.size()));
    }

    UINodeFileReport UINodeFileSession::Save(Scene& scene) {
        return Save(scene, CoreManager::GetFileSystem());
    }

    UINodeFileReport UINodeFileSession::Save(Scene& scene, const FileSystem& fileSystem) {
        // Named, because the FunctionRefs of `io` only point at them
        const auto read = [&fileSystem](StringView ref, String& text, String& error) {
            auto content = ReadTextFile(NodeFilePath(fileSystem, ref));
            if (!content) {
                error = content.error();
                return false;
            }
            text = eastl::move(*content);
            return true;
        };
        const auto write = [&fileSystem](StringView ref, StringView text, String& error) {
            const Path target = fileSystem.WriteTarget(NodeFilePath(fileSystem, ref));
            const auto written = WriteFileAtomically(target, text);
            if (!written) {
                error = written.error();
                return false;
            }
            NoteProjectFileWritten(fileSystem, target);
            return true;
        };
        const UINodeFileIo io{read, write};
        UINodeFileReport report;
        {
            const AuthoredView authored(scene);
            report = SaveUIRectsToNodeFiles(scene, Span<const IntrusivePtr<UIElement>>(_elements.data(), _elements.size()), io);
        }
        for (const String& note : report.notes) {
            LOG_WARNING("SceneEditor: {}", note);
        }
        if (report.filesWritten > 0) {
            LOG_INFO("SceneEditor: wrote the rects of {} UI element(s) into {} node file(s)", report.elementsPatched, report.filesWritten);
        }
        _elements.clear();
        return report;
    }

    void UINodeFileSession::Detach(Scene& scene) {
        _detached.clear();
        if (!_elements.empty()) {
            CollectPlaces(scene.GetRootNode());
            _elements.clear();
        }
    }

    void UINodeFileSession::CollectPlaces(SceneNode& node) {
        const Vector<UICanvasComponent*> canvases = CanvasesOf(node);
        for (size_t canvas = 0; canvas < canvases.size(); ++canvas) {
            for (const IntrusivePtr<UIElement>& element : _elements) {
                UIElementPath path;
                if (FindPathBelow(canvases[canvas]->GetRoot(), *element, path)) {
                    _detached.push_back({node.GetRuntimeId(), canvas, eastl::move(path), element->name});
                }
            }
        }
        for (const IntrusivePtr<SceneNode>& child : node.GetChildren()) {
            CollectPlaces(*child);
        }
    }

    void UINodeFileSession::Reattach(Scene& scene) {
        for (const Place& place : _detached) {
            const SceneNode* const node = FindNodeByRuntimeId(scene.GetRootNode(), place.node);
            if (node == nullptr) {
                continue;
            }
            const Vector<UICanvasComponent*> canvases = CanvasesOf(*node);
            UIElement* const element = place.canvas < canvases.size() ? FindElementAt(canvases[place.canvas]->GetRoot(), place.path) : nullptr;
            if (element != nullptr && element->name == place.name) {
                Note(IntrusivePtr<UIElement>(element));
            }
        }
        _detached.clear();
    }

    void UINodeFileSession::Clear() {
        _elements.clear();
        _detached.clear();
    }

}  // namespace BECore
