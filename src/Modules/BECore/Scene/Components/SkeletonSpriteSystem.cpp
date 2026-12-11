#include "SkeletonSpriteSystem.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/Renderer/IRenderer.h>
#include <BECore/Resource/TextureLibrary.h>
#include <Events/ApplicationEvents.h>

namespace BECore {

    SkeletonSpriteSystem::SkeletonSpriteSystem(Scene& /*scene*/) : _boundRevision(CoreManager::GetTextureLibrary().GetRevision()) {
        // Subscribed after the renderer's own handler, so it runs before the renderer destroys its device
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SkeletonSpriteSystem::OnApplicationCleanUp>(this);
    }

    SkeletonSpriteSet& SkeletonSpriteSystem::Acquire(const IntrusivePtr<SkeletonResource>& resource) {
        for (Entry& entry : _entries) {
            if (entry.resource == resource) {
                ++entry.holders;
                return *entry.set;
            }
        }
        Refresh();  // the others are as old as this bind may not be
        Entry& entry = _entries.emplace_back();
        entry.resource = resource;
        entry.set = MakeUnique<SkeletonSpriteSet>(resource->GetData());
        entry.holders = 1;
        if (!_isCleanedUp) {
            entry.set->Bind(ResolveLibrarySprite);
        }
        return *entry.set;
    }

    void SkeletonSpriteSystem::Release(const SkeletonResource& resource) {
        for (size_t i = 0; i < _entries.size(); ++i) {
            if (_entries[i].resource.Get() != &resource) {
                continue;
            }
            if (--_entries[i].holders == 0) {
                _entries.erase(_entries.begin() + i);
            }
            return;
        }
    }

    void SkeletonSpriteSystem::Refresh() {
        const uint32_t revision = CoreManager::GetTextureLibrary().GetRevision();
        if (revision == _boundRevision) {
            return;
        }
        _boundRevision = revision;
        BindAll();
    }

    const SkeletonSpriteSet* SkeletonSpriteSystem::FindSet(const SkeletonResource& resource) const {
        for (const Entry& entry : _entries) {
            if (entry.resource.Get() == &resource) {
                return entry.set.get();
            }
        }
        return nullptr;
    }

    void SkeletonSpriteSystem::BindAll() {
        if (_isCleanedUp) {
            return;
        }
        for (Entry& entry : _entries) {
            entry.set->Bind(ResolveLibrarySprite);
        }
    }

    void SkeletonSpriteSystem::OnApplicationCleanUp() {
        if (const auto& renderer = CoreManager::GetRenderer()) {
            renderer->WaitIdle();
        }
        for (Entry& entry : _entries) {
            entry.set->Release();
        }
        _isCleanedUp = true;
    }

}  // namespace BECore
