#pragma once

#include <BECore/Renderer/Gpu/IGpuDepthTexture.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Types/Containers.h>
#include <cstdint>

namespace BECore {

    template <typename TOwned>
    class GpuOwnedList;

    /**
     * The handles a resource owns, for as long as it lives: a member of the resource. The destructor hands them to TOwner::Release(). An
     * owner that is destroyed first releases them, Get() answers empty handles from then on and the destructor does nothing.
     *
     * TOwner keeps these in a GpuOwnedList and lets this class call its Adopt(GpuOwned&), which adds to the list, and Release(GpuOwned&),
     * which takes off it with the release of the backend. THandles can be moved, and its value initialized form holds nothing.
     */
    template <typename THandles, typename TOwner>
    class GpuOwned {
    public:
        using Handles = THandles;

        /// @p owner is ready to release, and lives until this object does or it lets go
        GpuOwned(TOwner& owner, THandles handles) : _owner(&owner), _handles(std::move(handles)) {
            owner.Adopt(*this);
        }
        ~GpuOwned() {
            if (_owner != nullptr) {
                _owner->Release(*this);
            }
        }

        // The owner keeps the address
        GpuOwned(const GpuOwned&) = delete;
        GpuOwned& operator=(const GpuOwned&) = delete;

        [[nodiscard]] const THandles& Get() const {
            return _handles;
        }
        /// The owner, null once it let go
        [[nodiscard]] TOwner* GetOwner() const {
            return _owner;
        }
        /// False for a resource of another backend, and of an earlier start of the same one: its handles are no use to @p owner
        [[nodiscard]] bool IsOwnedBy(const TOwner& owner) const {
            return _owner == &owner;
        }
        /// Handles made anew for a resource that is still owned and whose owner emptied it. Only for a THandles with IsEmpty()
        void Adopt(THandles handles) {
            ASSERT(_owner != nullptr && _handles.IsEmpty(), "only a resource its owner holds, and has emptied, takes new handles");
            _handles = std::move(handles);
        }
        /// Exchanges the handles with @p other of the same owner, both staying where they are. False, nothing changed, otherwise: a handle
        /// means nothing to another owner than the one that releases it
        [[nodiscard]] bool SwapHandles(GpuOwned& other) {
            if (_owner == nullptr || _owner != other._owner) {
                return false;
            }
            std::swap(_handles, other._handles);
            return true;
        }

    private:
        friend class GpuOwnedList<GpuOwned>;

        TOwner* _owner = nullptr;
        THandles _handles{};
    };

    /**
     * The GpuOwned objects alive of one owner, by address. It releases nothing by itself: a call that lets go takes the release of the
     * backend. Main thread only.
     */
    template <typename TOwned>
    class GpuOwnedList {
    public:
        void Add(TOwned& owned) {
            _owned.push_back(&owned);
        }
        /// Takes @p owned off the list: @p release gets its handles, and from then on it is empty and has no owner
        template <typename TRelease>
        void Release(TOwned& owned, TRelease&& release) {
            const auto found = std::find(_owned.begin(), _owned.end(), &owned);
            ASSERT(found != _owned.end());
            if (found != _owned.end()) {
                _owned.erase_unsorted(found);
            }
            LetGo(owned, release);
        }
        /// Release() of every one
        template <typename TRelease>
        void ReleaseAll(TRelease&& release) {
            for (TOwned* owned : _owned) {
                LetGo(*owned, release);
            }
            _owned.clear();
        }
        /// @p change may rewrite the handles of each, which stays owned
        template <typename TChange>
        void ForEach(TChange&& change) {
            for (TOwned* owned : _owned) {
                change(owned->_handles);
            }
        }
        /// Lets go of those whose handles @p disowned answers true for, releasing nothing
        template <typename TPredicate>
        void DisownIf(TPredicate&& disowned) {
            for (TOwned* owned : _owned) {
                if (disowned(std::as_const(owned->_handles))) {
                    owned->_owner = nullptr;
                }
            }
            _owned.erase(std::remove_if(_owned.begin(), _owned.end(), [](const TOwned* owned) { return owned->_owner == nullptr; }), _owned.end());
        }
        /// One whose handles @p matches answers true for, else null
        template <typename TPredicate>
        [[nodiscard]] const TOwned* FindIf(TPredicate&& matches) const {
            const auto found = std::find_if(_owned.begin(), _owned.end(), [&matches](const TOwned* owned) { return matches(owned->Get()); });
            return found != _owned.end() ? *found : nullptr;
        }

    private:
        template <typename TRelease>
        static void LetGo(TOwned& owned, TRelease& release) {
            release(owned._handles);
            owned._handles = {};
            owned._owner = nullptr;
        }

        Vector<TOwned*> _owned;
    };

    /**
     * The handles' part of ITexture::TakeContent() for textures that hold them in an Optional, which is empty for a failed one. False, nothing
     * changed, when @p fresh holds none of a live owner, or one of another owner than @p held. A failed @p held gets empty handles of that
     * owner to trade, and @p fresh ends up failed.
     */
    template <typename TOwned>
    [[nodiscard]] bool TradeGpuContent(Optional<TOwned>& held, Optional<TOwned>& fresh) {
        if (!fresh || fresh->GetOwner() == nullptr) {
            return false;
        }
        const bool failed = !held;
        if (failed) {
            held.emplace(*fresh->GetOwner(), typename TOwned::Handles{});
        }
        if (!held->SwapHandles(*fresh)) {
            return false;
        }
        if (failed) {
            fresh.reset();
        }
        return true;
    }

    /// The size and the written state of a depth texture whose backend tells by a flag whether a pass has written it
    class GpuDepthTextureBase : public IGpuDepthTexture {
    public:
        [[nodiscard]] bool IsWritten() const {
            return _written;
        }
        void MarkWritten() {
            _written = true;
        }

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        DepthFormat GetFormat() const override {
            return DepthFormat::Depth32Float;
        }

    protected:
        GpuDepthTextureBase(uint32_t width, uint32_t height) : _width(width), _height(height) {}

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        bool _written = false;
    };

    /// The size, the format and the written state of a render target whose backend tells by a flag whether something has written it
    class GpuRenderTargetBase : public IRenderTarget {
    public:
        [[nodiscard]] bool IsWritten() const {
            return _written;
        }
        void MarkWritten() {
            _written = true;
        }

        uint32_t GetWidth() const override {
            return _width;
        }
        uint32_t GetHeight() const override {
            return _height;
        }
        ColorFormat GetColorFormat() const override {
            return _colorFormat;
        }

    protected:
        GpuRenderTargetBase(uint32_t width, uint32_t height, ColorFormat format) : _width(width), _height(height), _colorFormat(format) {}

        /// The content is undefined again, as after the target got new storage
        void ForgetContent() {
            _written = false;
        }

    private:
        uint32_t _width = 0;
        uint32_t _height = 0;
        ColorFormat _colorFormat = ColorFormat::Output;
        bool _written = false;
    };

}  // namespace BECore
