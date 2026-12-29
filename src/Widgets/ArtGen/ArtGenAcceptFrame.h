#pragma once

#include <BECore/Control/ControlTypes.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/FileSystem/ProjectFolder.h>
#include <BECore/Format/Format.h>
#include <BECore/GameManager/CoreManager.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Scene/Scene.h>
#include <BECore/Scene/SceneManager.h>
#include <BECore/Scene/SceneNode.h>
#include <BECore/Types/Types.h>
#include <BECore/Utils/FunctionRef.h>
#include <Widgets/ArtGen/ArtGenAccept.h>
#include <Widgets/ArtGen/ArtGenAnswers.h>
#include <cstdint>
#include <expected>

/// What the accepts of the kinds of art share; only their .cpp files include this
namespace BECore {

    /// Offers @p reload the TComponent of @p root and of every node under it; returns how many it says it reloaded
    template <typename TComponent>
    uint32_t ReloadComponentsUnder(SceneNode& root, FunctionRef<bool(TComponent&)> reload) {
        uint32_t count = 0;
        if (auto component = root.GetComponent<TComponent>()) {
            if (reload(*component)) {
                ++count;
            }
        }
        for (const auto& child : root.GetChildren()) {
            count += ReloadComponentsUnder<TComponent>(*child, reload);
        }
        return count;
    }

    /// The component that plays one kind of art by its path
    template <typename TComponent>
    struct ArtGenPlayer {
        StringView component;  // as a refusal names it
        PoolString TComponent::* path;
        void (TComponent::*reload)();
        uint32_t (*reloadUsing)(SceneNode& root, PoolString path);
        Optional<uint32_t> ArtGenAcceptAnswer::* reloaded;
    };

    /// The file an accept wrote
    struct ArtGenAcceptedFile {
        String path;  // the virtual path the component names
        Path file;
    };

    /**
     * @brief The accept of art that a component plays: @p write puts it into the app's assets and fills the members of the answer that are
     * its kind's, then the cached file of that path is dropped, the active scene's players of it are reloaded and, with @p node, the path is
     * put on its player as one step of the scene edit history.
     *
     * A failure is `artgen_accept_failed`; a node without the component fails before @p write is called.
     */
    template <typename TComponent>
    std::expected<ArtGenAcceptAnswer, ControlError> AcceptForPlayer(const ArtGenPlayer<TComponent>& player, SceneNode* node,
                                                                    FunctionRef<std::expected<ArtGenAcceptedFile, String>(const Path& assetsDir, ArtGenAcceptAnswer& reply)> write) {
        auto fail = [](const String& message) { return std::unexpected(ControlError{String("artgen_accept_failed"), message}); };
        const Path assetsDir = CoreManager::GetFileSystem().GetMountedPath(MountPoints::assets);
        if (assetsDir.Empty()) {
            return fail(String("the app has no assets folder"));
        }
        if (node != nullptr && !node->GetComponent<TComponent>()) {
            return fail(Format("'{}' has no {}", node->GetName().ToStringView(), player.component));
        }
        ArtGenAcceptAnswer reply;
        auto written = write(assetsDir, reply);
        if (!written) {
            return fail(written.error());
        }
        NoteProjectFileWritten(CoreManager::GetFileSystem(), written->file);
        // The old file of this path may be cached: drop it, so a load by path and every player of the scene read the new one
        const PoolString path = PoolString::Intern(written->path);
        CoreManager::GetResourceManager().Evict(written->path);
        uint32_t reloaded = 0;
        if (Scene* scene = CoreManager::GetSceneManager().GetActiveScene()) {
            reloaded = player.reloadUsing(scene->GetRootNode(), path);
        }
        reply.*player.reloaded = reloaded;
        if (node != nullptr) {
            auto component = node->GetComponent<TComponent>();
            WriteArtGenStep(*component, "Use {} on {}"_format(path.CStr(), node->GetName().CStr()), [&component, &player, path] {
                (*component).*player.path = path;
                ((*component).*player.reload)();
            });
            reply.usedOn = String(node->GetName().ToStringView());
        }
        return reply;
    }

}  // namespace BECore
