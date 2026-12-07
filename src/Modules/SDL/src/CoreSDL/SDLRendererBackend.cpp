#include "SDLRendererBackend.h"

#include <BECore/GameManager/CoreManager.h>
#include <BECore/MainWindow/IMainWindow.h>
#include <BECore/Memory/MemTag.h>
#include <BECore/Profiler/Alloc/AllocTracker.h>
#include <BECore/Renderer/IRenderTarget.h>
#include <BECore/Renderer/ITexture.h>
#include <BECore/Renderer/MipChain.h>
#include <BECore/Resource/ResourceManager.h>
#include <BECore/Text/FontAtlasLibrary.h>
#include <BECore/UI/UIBoxTextureCache.h>
#include <CoreSDL/SDLMainWindow.h>
#include <CoreSDL/SDLRenderTarget.h>
#include <CoreSDL/SDLTexture.h>
#include <CoreSDL/SDLTextureLoader.h>
#include <Events/ApplicationEvents.h>
#include <Events/RenderEvents.h>
#include <Generated/SDLRendererBackend.gen.hpp>
#include <SDL3/SDL.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <imgui.h>

namespace BECore {

    namespace {

        constexpr const char* kSoftwareRenderer = "software";
        constexpr float kChannelMax = 255.0f;
        constexpr int kFloatsPerColor = 4;
        constexpr uint8_t kOpaqueAlpha = 255;
        constexpr Color kOpaqueBlack{0, 0, 0, 255};  // the colour of a target pass that no Clear() named

        // The SDL blend mode of an IRenderer blend mode: straight alpha, additive, and `src * dst + dst * (1 - a)`
        SDL_BlendMode ToSDLBlendMode(BlendMode mode) {
            switch (mode) {
                case BlendMode::Add:
                    return SDL_BLENDMODE_ADD;
                case BlendMode::Multiply:
                    return SDL_BLENDMODE_MUL;
                case BlendMode::Alpha:
                    break;
            }
            return SDL_BLENDMODE_BLEND;
        }

        // The texture is shared, so its modulation and blend mode are set on every draw: an untinted or an alpha draw after a tinted or an additive one must not inherit them
        void ApplyTextureState(SDL_Texture* handle, const Color& tint, BlendMode mode) {
            SDL_SetTextureBlendMode(handle, ToSDLBlendMode(mode));
            SDL_SetTextureColorMod(handle, tint.r, tint.g, tint.b);
            SDL_SetTextureAlphaMod(handle, tint.a);
        }

        bool SpansLessThanATexel(float span, uint32_t side, uint32_t level) {
            return span > 0.0f && span * static_cast<float>(MipChain::LevelSide(side, level)) < static_cast<float>(side);
        }

        // The level a textured draw is made from. With @p wholeTexels it is no deeper than the one on which a source of @p spanX by @p spanY
        // texels of level 0 still covers a texel along each axis it has an extent on: SDL's software renderer cuts a source rect to whole
        // texels and draws nothing from less than one
        uint32_t ChooseDrawLevel(const SDLTexture& texture, float texelsPerPixel, float spanX, float spanY, bool wholeTexels) {
            uint32_t level = MipChain::ChooseLevel(texelsPerPixel, texture.GetMipLevelCount());
            const auto width = static_cast<uint32_t>(texture.GetWidth());
            const auto height = static_cast<uint32_t>(texture.GetHeight());
            while (wholeTexels && level > 0 && (SpansLessThanATexel(spanX, width, level) || SpansLessThanATexel(spanY, height, level))) {
                --level;
            }
            return level;
        }

        // What an immediate textured quad is drawn from
        struct QuadSource {
            SDL_Texture* handle = nullptr;
            Optional<SDL_FRect> part;  // in the texels of that level; absent for the whole picture

            [[nodiscard]] const SDL_FRect* GetPart() const {
                return part ? &*part : nullptr;
            }
        };

        // The level and the source rect on it for the texels of @p srcRect (null or empty: all) that land on @p out, in output pixels
        QuadSource ChooseQuadSource(const SDLTexture& texture, const Rect* srcRect, const Rect& out, bool wholeTexels) {
            const float width = texture.GetWidth();
            const float height = texture.GetHeight();
            const bool whole = !srcRect || srcRect->IsEmpty();
            const Rect source = whole ? Rect{0.0f, 0.0f, width, height} : *srcRect;
            const float texelsPerPixel = std::max(source.w / std::abs(out.w), source.h / std::abs(out.h));
            const uint32_t level = ChooseDrawLevel(texture, texelsPerPixel, source.w, source.h, wholeTexels);

            QuadSource result{texture.GetLevelTexture(level), {}};
            if (!whole) {
                // By the real size of the level: below an odd side it is not the base size over a power of two
                const float scaleX = static_cast<float>(MipChain::LevelSide(static_cast<uint32_t>(width), level)) / width;
                const float scaleY = static_cast<float>(MipChain::LevelSide(static_cast<uint32_t>(height), level)) / height;
                result.part = SDL_FRect{source.x * scaleX, source.y * scaleY, source.w * scaleX, source.h * scaleY};
            }
            return result;
        }

        // The level of one textured triangle whose positions are in output pixels
        uint32_t ChooseTriangleLevel(const SDLTexture& texture, const GeometryVertex& a, const GeometryVertex& b, const GeometryVertex& c, bool wholeTexels) {
            const float width = texture.GetWidth();
            const float height = texture.GetHeight();
            const float texelsPerPixel = MipChain::TexelsPerPixel(a, b, c, width, height);
            const float spanX = (std::max({a.u, b.u, c.u}) - std::min({a.u, b.u, c.u})) * width;
            const float spanY = (std::max({a.v, b.v, c.v}) - std::min({a.v, b.v, c.v})) * height;
            return ChooseDrawLevel(texture, texelsPerPixel, spanX, spanY, wholeTexels);
        }

        // The pixels of whatever @p renderer has bound, the back buffer or a target
        CaptureResult ReadBoundPixels(SDL_Renderer* renderer) {
            SDL_Surface* surface = SDL_RenderReadPixels(renderer, nullptr);
            if (!surface) {
                return std::unexpected(Format("SDL_RenderReadPixels failed: {}", SDL_GetError()));
            }
            SDL_Surface* rgba = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
            SDL_DestroySurface(surface);
            if (!rgba) {
                return std::unexpected(Format("converting the captured pixels failed: {}", SDL_GetError()));
            }

            PixelBuffer image;
            image.width = static_cast<uint32_t>(rgba->w);
            image.height = static_cast<uint32_t>(rgba->h);
            const size_t rowBytes = static_cast<size_t>(rgba->w) * 4;
            image.rgba.resize(rowBytes * static_cast<size_t>(rgba->h));
            const auto* source = static_cast<const uint8_t*>(rgba->pixels);
            for (int row = 0; row < rgba->h; ++row) {  // the surface may pad its rows
                std::copy_n(source + static_cast<size_t>(row) * static_cast<size_t>(rgba->pitch), rowBytes, image.rgba.begin() + static_cast<ptrdiff_t>(static_cast<size_t>(row) * rowBytes));
            }
            SDL_DestroySurface(rgba);
            return image;
        }

    }  // namespace

    bool SDLRendererBackend::Initialize(IMainWindow& window) {
        BE_PROFILE_SCOPE("SDLRenderer::Initialize");
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(&window);
        if (!sdlWindow) {
            return false;
        }

        // A headless window has no GPU surface behind it: only the software renderer works there
        _renderer = SDL_CreateRenderer(sdlWindow->GetSDLWindow(), sdlWindow->IsHeadless() ? kSoftwareRenderer : nullptr);
        if (!_renderer) {
            LOG_ERROR("SDLRendererBackend: cannot create the renderer: {}", SDL_GetError());
            return false;
        }

        const char* rendererName = SDL_GetRendererName(_renderer);
        _software = rendererName && std::strcmp(rendererName, kSoftwareRenderer) == 0;
        if (_software && sdlWindow->GetBackend() == RenderBackendChoice::SdlGpu) {
            // SDL falls back to its software renderer when no GPU one starts; a silent fallback would give a benchmark of the wrong thing
            LOG_ERROR("SDLRendererBackend: the hardware renderer was asked for and SDL made the software one");
            SDL_DestroyRenderer(_renderer);
            _renderer = nullptr;
            _software = false;
            return false;
        }
        LOG_INFO("SDLRendererBackend: renderer '{}'", rendererName ? rendererName : "?");
        SetBatchingEnabled(true);

#ifdef __EMSCRIPTEN__
        // In the browser a frame is a requestAnimationFrame. A renderer made without vsync makes SDL set the swap interval to 0 when
        // the first frame has run, which turns the main loop into setTimeout(0) ticks: busy, and not in step with the display
        // (emscripten warns "rendering without using requestAnimationFrame" in a Debug build). Interval 1 keeps the loop on rAF.
        if (!SDL_SetRenderVSync(_renderer, 1)) {
            LOG_WARNING("SDLRendererBackend: cannot turn vsync on: {}", SDL_GetError());
        }
#else
        if (_uncapped && !SDL_SetRenderVSync(_renderer, 0)) {
            LOG_WARNING("SDLRendererBackend: cannot turn vsync off: {}", SDL_GetError());
        }
#endif

        Subscribe<RenderEvents::RenderPresentEvent, &SDLRendererBackend::OnRenderPresent>(this);
        Subscribe<RenderEvents::ImGuiInitEvent, &SDLRendererBackend::OnImGuiInit>(this);
        Subscribe<RenderEvents::ImGuiShutdownEvent, &SDLRendererBackend::OnImGuiShutdown>(this);
        Subscribe<RenderEvents::ImGuiNewFrameEvent, &SDLRendererBackend::OnImGuiNewFrame>(this);
        Subscribe<RenderEvents::ImGuiRenderEvent, &SDLRendererBackend::OnImGuiRender>(this);
        Subscribe<ApplicationEvents::ApplicationCleanUpEvent, &SDLRendererBackend::Destroy>(this);
        Subscribe<RenderEvents::DeviceResetEvent, &SDLRendererBackend::OnDeviceReset>(this);

        return true;
    }

    GeometryDetail SDLRendererBackend::GetGeometryDetail() const {
        return _software ? GeometryDetail::Reduced : GeometryDetail::Full;
    }

    SDLRendererBackend::~SDLRendererBackend() {
        ReleaseTargets();
    }

    void SDLRendererBackend::ReleaseTargets() {
        _currentTarget = nullptr;
        for (SDLRenderTarget* target : _targets) {
            target->OnRendererDestroyed();
        }
        _targets.clear();
    }

    void SDLRendererBackend::OnDeviceReset(const RenderEvents::DeviceResetEvent& event) {
        if (!_renderer) {
            return;
        }
        if (event.targetsOnly) {
            // Only the pictures are gone: every target the engine keeps is drawn again each frame
            LOG_INFO("SDLRendererBackend: the render targets were reset");
            return;
        }
        // Every old handle goes before a new one is made: the new context reuses the names, and a late SDL_DestroyTexture of a dead
        // texture would free a live one
        DiscardBatch();
        UnsetRenderTarget();
        CoreManager::GetFontAtlasLibrary().Clear();
        CoreManager::GetUIBoxTextureCache().Clear();
        const bool imgui = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().BackendRendererUserData != nullptr;
        if (imgui) {
            ImGui_ImplSDLRenderer3_DestroyDeviceObjects();
        }
        Vector<SDLTexture*> files;
        CoreManager::GetResourceManager().GetCache().ForEach([&files](PoolString /*path*/, IResource& resource) {
            auto* texture = dynamic_cast<SDLTexture*>(&resource);
            if (texture != nullptr && texture->GetSDLTexture() != nullptr) {
                files.push_back(texture);
            }
        });
        for (SDLTexture* texture : files) {
            texture->_levels.Destroy();
        }
        for (SDLRenderTarget* target : _targets) {
            SDL_DestroyTexture(target->_texture);
            target->_texture = nullptr;
        }

        size_t failed = 0;
        for (SDLTexture* texture : files) {
            std::expected<SDLMipTextures, String> uploaded = SDLTextureLoader::UploadFile(*this, texture->_path);
            if (uploaded) {
                texture->_levels = std::move(*uploaded);
            } else {
                ++failed;  // the texture draws nothing from now on (CanDrawTexture)
                LOG_ERROR("SDLRendererBackend: after a device reset, {}", uploaded.error());
            }
        }
        for (SDLRenderTarget* target : _targets) {
            target->_texture = MakeTargetTexture(target->_width, target->_height);
        }
        if (imgui) {
            ImGui_ImplSDLRenderer3_CreateDeviceObjects();
        }
        // A texture made from pixels (IRenderer::CreateTexture) has no source to read again: the atlases and box textures above are made
        // again at their next draw, anything else is its owner's (RenderEvents::DeviceResetEvent)
        LOG_WARNING("SDLRendererBackend: device reset, made {} file textures and {} render targets again ({} failed)", files.size() - failed, _targets.size(), failed);
    }

    void SDLRendererBackend::Destroy() {
        DiscardBatch();              // its texture and its target go with the renderer
        _captureCallback = nullptr;  // nothing will be presented any more
        _captureTarget = nullptr;
        ReleaseTargets();  // before the renderer: SDL frees a texture with its renderer, and a target must not free it a second time
        if (_renderer) {
            SDL_DestroyRenderer(_renderer);
            _renderer = nullptr;
            _software = false;
        }
        _frameOpen = false;
    }

    void SDLRendererBackend::BeginFrame(const Color& clearColor) {
        Flush();
        if (_renderer) {
            SDL_SetRenderDrawColor(_renderer, clearColor.r, clearColor.g, clearColor.b, clearColor.a);
            SDL_RenderClear(_renderer);
        }
        _frameOpen = true;
    }

    void SDLRendererBackend::EndFrame() {
        Flush();
    }

    void SDLRendererBackend::Clear(const Color& color) {
        Flush();  // what was drawn before the clear must not land after it
        _nextTargetClear = color;
        if (_renderer && !_frameOpen) {  // inside a frame the back buffer keeps the colour of BeginFrame()
            SDL_SetRenderDrawColor(_renderer, color.r, color.g, color.b, color.a);
            SDL_RenderClear(_renderer);
        }
    }

    void SDLRendererBackend::Present() {
        PresentFrame();
    }

    IntrusivePtr<ITexture> SDLRendererBackend::CreateTexture(const uint8_t* rgba, uint32_t width, uint32_t height, TextureMips mips) {
        BE_PROFILE_SCOPE("SDLRenderer::CreateTexture");
        if (!_renderer || !rgba || width == 0 || height == 0) {
            return {};
        }
        std::expected<SDLMipTextures, String> levels = SDLMipTextures::Upload(*this, rgba, width, height, mips);
        if (!levels) {
            LOG_ERROR("SDLRendererBackend: {}", levels.error());
            return {};
        }

        auto texture = New<SDLTexture>();
        texture->SetLoaded(TexturePaths::memory, std::move(*levels), static_cast<float>(width), static_cast<float>(height));
        return texture;
    }

    bool SDLRendererBackend::QueueGeometry(const RenderBatch& batch) {
        if (!_renderer) {
            return false;
        }
        const SDLTexture* texture = nullptr;
        if (batch.texture) {
            texture = dynamic_cast<const SDLTexture*>(batch.texture.Get());
            if (!texture || !texture->GetSDLTexture()) {
                return false;
            }
        }

        const Span<const GeometryVertex> vertices{batch.vertices.data(), batch.vertices.size()};
        const Span<const int> indices{batch.indices.data(), batch.indices.size()};
        _geometryPositions.resize(vertices.size() * 2);
        _geometryColors.resize(vertices.size() * kFloatsPerColor);
        _geometryTexCoords.resize(vertices.size() * 2);
        for (size_t i = 0; i < vertices.size(); ++i) {
            const GeometryVertex& vertex = vertices[i];
            _geometryPositions[i * 2] = vertex.x;
            _geometryPositions[i * 2 + 1] = vertex.y;
            _geometryColors[i * kFloatsPerColor] = static_cast<float>(vertex.color.r) / kChannelMax;
            _geometryColors[i * kFloatsPerColor + 1] = static_cast<float>(vertex.color.g) / kChannelMax;
            _geometryColors[i * kFloatsPerColor + 2] = static_cast<float>(vertex.color.b) / kChannelMax;
            _geometryColors[i * kFloatsPerColor + 3] = static_cast<float>(vertex.color.a) / kChannelMax;
            _geometryTexCoords[i * 2] = vertex.u;
            _geometryTexCoords[i * 2 + 1] = vertex.v;
        }

        // The blend mode of the batch, not of the renderer: it may have changed since the draws were appended
        const bool drawn = texture && texture->GetMipLevelCount() > 1 ? RenderByLevel(*texture, vertices, indices, batch.blend)
                                                                      : RenderTriangles(texture ? texture->GetSDLTexture() : nullptr, 0, vertices.size(), indices, batch.blend);
        if (!drawn) {
            return false;
        }
        CountGeometryUpload((_geometryPositions.size() + _geometryColors.size() + _geometryTexCoords.size()) * sizeof(float) + indices.size() * sizeof(int));
        return true;
    }

    bool SDLRendererBackend::RenderByLevel(const SDLTexture& texture, Span<const GeometryVertex> vertices, Span<const int> indices, BlendMode blend) {
        const auto levelAt = [&](size_t first) { return ChooseTriangleLevel(texture, vertices[indices[first]], vertices[indices[first + 1]], vertices[indices[first + 2]], _software); };
        size_t begin = 0;
        uint32_t level = levelAt(0);
        for (size_t next = kIndicesPerTriangle; next < indices.size(); next += kIndicesPerTriangle) {
            const uint32_t nextLevel = levelAt(next);
            if (nextLevel == level) {
                continue;
            }
            if (!RenderRun(texture.GetLevelTexture(level), indices.subspan(begin, next - begin), blend)) {
                return false;
            }
            begin = next;
            level = nextLevel;
        }
        if (begin == 0) {  // one level for every triangle: the draw goes as it came
            return RenderTriangles(texture.GetLevelTexture(level), 0, vertices.size(), indices, blend);
        }
        return RenderRun(texture.GetLevelTexture(level), indices.subspan(begin), blend);
    }

    bool SDLRendererBackend::RenderRun(SDL_Texture* handle, Span<const int> indices, BlendMode blend) {
        const auto [lowest, highest] = std::minmax_element(indices.begin(), indices.end());
        const int first = *lowest;
        const int last = *highest;
        _geometryRunIndices.resize(indices.size());
        for (size_t i = 0; i < indices.size(); ++i) {
            _geometryRunIndices[i] = indices[i] - first;
        }
        return RenderTriangles(handle, static_cast<size_t>(first), static_cast<size_t>(last - first) + 1, {_geometryRunIndices.data(), _geometryRunIndices.size()}, blend);
    }

    bool SDLRendererBackend::RenderTriangles(SDL_Texture* handle, size_t firstVertex, size_t vertexCount, Span<const int> indices, BlendMode blend) {
        // An untextured draw blends by the draw mode; a texture by its own, set on every draw as in DrawTexture() (the colors multiply the texel, SDL ignores the modulation of the texture here)
        const SDL_BlendMode blendMode = ToSDLBlendMode(blend);
        if (handle) {
            SDL_SetTextureBlendMode(handle, blendMode);
        } else {
            SDL_SetRenderDrawBlendMode(_renderer, blendMode);
        }
        const bool drawn =
            SDL_RenderGeometryRaw(_renderer, handle, _geometryPositions.data() + firstVertex * 2, 2 * sizeof(float),
                                  reinterpret_cast<const SDL_FColor*>(_geometryColors.data() + firstVertex * kFloatsPerColor), kFloatsPerColor * sizeof(float),
                                  _geometryTexCoords.data() + firstVertex * 2, 2 * sizeof(float), static_cast<int>(vertexCount), indices.data(), static_cast<int>(indices.size()), sizeof(int));
        if (!drawn) {
            LOG_ERROR("SDLRendererBackend: DrawGeometry failed: {}", SDL_GetError());
        }
        return drawn;
    }

    bool SDLRendererBackend::BatchesRect(const RenderQuad& quad) const {
        // Proved byte-equal to SDL_RenderFillRect by SDLCaptureTest: a rect whose output edges lie on whole pixels, opaque, or under a blend mode whose
        // triangle path rounds as the rect path does. A fractional edge, a translucent straight-alpha color and a rect without extent differ.
        const Rect& out = quad.destination;
        const auto whole = [](float value) { return value == std::floor(value); };
        if (!(out.w > 0.0f && out.h > 0.0f) || !whole(out.x) || !whole(out.y) || !whole(out.w) || !whole(out.h)) {
            return false;
        }
        return GetBlendMode() != BlendMode::Alpha || quad.color.a == kOpaqueAlpha;
    }

    bool SDLRendererBackend::MayGather(const RenderQuad& quad) const {
        if (BatchesEverything()) {
            return true;
        }
        // A turned rect is geometry either way
        if (quad.texture) {
            return false;
        }
        return quad.IsTransformed() || BatchesRect(quad);
    }

    void SDLRendererBackend::DrawQuadNow(const RenderQuad& quad) {
        if (!quad.texture) {
            if (quad.IsTransformed()) {
                IRenderer::DrawQuadNow(quad);
                return;
            }
            SDL_SetRenderDrawBlendMode(_renderer, ToSDLBlendMode(GetBlendMode()));
            SDL_SetRenderDrawColor(_renderer, quad.color.r, quad.color.g, quad.color.b, quad.color.a);
            const SDL_FRect rect{quad.destination.x, quad.destination.y, quad.destination.w, quad.destination.h};
            SDL_RenderFillRect(_renderer, &rect);
            CountDraw(nullptr, kQuadTriangles);
            return;
        }

        auto* sdlTexture = dynamic_cast<SDLTexture*>(quad.texture);
        if (!sdlTexture || !sdlTexture->GetSDLTexture()) {
            return;
        }
        const SDL_FRect dst{quad.destination.x, quad.destination.y, quad.destination.w, quad.destination.h};
        const QuadSource source = ChooseQuadSource(*sdlTexture, quad.source, quad.destination, _software);
        ApplyTextureState(source.handle, quad.color, GetBlendMode());
        if (quad.IsTransformed()) {
            // Not as geometry: the software renderer takes two triangles that form an upright rectangle for a plain blit that only flips (so a
            // quad turned by exactly 90 degrees comes out unturned), and its triangle path maps the UVs onto texels 0 to n-1.
            // SDL_RenderTextureRotated is exact on every SDL renderer
            const SDL_FPoint center{quad.pivotX, quad.pivotY};
            int flip = SDL_FLIP_NONE;
            if (quad.flipX) {
                flip |= SDL_FLIP_HORIZONTAL;
            }
            if (quad.flipY) {
                flip |= SDL_FLIP_VERTICAL;
            }
            SDL_RenderTextureRotated(_renderer, source.handle, source.GetPart(), &dst, static_cast<double>(quad.rotation), &center, static_cast<SDL_FlipMode>(flip));
        } else {
            SDL_RenderTexture(_renderer, source.handle, source.GetPart(), &dst);
        }
        CountDraw(quad.texture, kQuadTriangles);
    }

    void SDLRendererBackend::DrawGeometryNow(const RenderBatch& draw) {
        BE_PROFILE_SCOPE("SDLRenderer::DrawGeometry");
        if (QueueGeometry(draw)) {
            CountDraw(draw.texture.Get(), draw.indices.size() / kIndicesPerTriangle);
        }
    }

    bool SDLRendererBackend::CanDrawTexture(const ITexture& texture) const {
        const auto* sdlTexture = dynamic_cast<const SDLTexture*>(&texture);
        return sdlTexture != nullptr && sdlTexture->GetSDLTexture() != nullptr;
    }

    void SDLRendererBackend::SubmitBatch(const RenderBatch& batch) {
        BE_PROFILE_SCOPE("SDLRenderer::SubmitBatch");
        QueueGeometry(batch);
    }

    void SDLRendererBackend::OnClipRectChanged() {
        if (!_renderer) {
            return;
        }
        const Optional<Rect> clip = GetClipRect();
        if (!clip) {
            SDL_SetRenderClipRect(_renderer, nullptr);
            return;
        }
        // Grow to whole pixels, so a rect on a fraction never cuts a pixel that it touches
        const int left = static_cast<int>(std::floor(clip->x));
        const int top = static_cast<int>(std::floor(clip->y));
        const int right = static_cast<int>(std::ceil(clip->x + clip->w));
        const int bottom = static_cast<int>(std::ceil(clip->y + clip->h));
        const SDL_Rect rect{left, top, right - left, bottom - top};
        SDL_SetRenderClipRect(_renderer, &rect);
    }

    SDL_Texture* SDLRendererBackend::MakeTargetTexture(uint32_t width, uint32_t height) {
        SDL_Texture* handle = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, static_cast<int>(width), static_cast<int>(height));
        if (!handle) {
            LOG_ERROR("SDLRendererBackend: cannot create a {}x{} render target: {}", width, height, SDL_GetError());
            return nullptr;
        }
        // ImGui draws the target as an image with alpha; the explicit mode does not depend on SDL's default for a target texture
        SDL_SetTextureBlendMode(handle, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(handle, SDL_SCALEMODE_LINEAR);
        return handle;
    }

    IntrusivePtr<IRenderTarget> SDLRendererBackend::CreateRenderTarget(uint32_t width, uint32_t height) {
        BE_PROFILE_SCOPE("SDLRenderer::CreateRenderTarget");
        if (!_renderer || width == 0 || height == 0) {
            return {};
        }
        SDL_Texture* handle = MakeTargetTexture(width, height);
        if (!handle) {
            return {};
        }
        auto target = New<SDLRenderTarget>(*this, handle, width, height);
        _targets.push_back(target.Get());
        return target;
    }

    void SDLRendererBackend::SetRenderTarget(IRenderTarget* target) {
        Flush();  // the batch belongs to the target it was drawn for
        if (!target) {
            UnsetRenderTarget();
            return;
        }
        auto* sdlTarget = dynamic_cast<SDLRenderTarget*>(target);
        if (!_renderer || !sdlTarget || !sdlTarget->GetSDLTexture()) {
            if (!_foreignTargetWarned) {
                _foreignTargetWarned = true;
                LOG_ERROR("SDLRendererBackend: SetRenderTarget got a target that is not a live target of this renderer, so the back buffer stays");
            }
            return;
        }
        if (!SDL_SetRenderTarget(_renderer, sdlTarget->GetSDLTexture())) {
            LOG_ERROR("SDLRendererBackend: cannot set the render target: {}", SDL_GetError());
            return;
        }
        _currentTarget = sdlTarget;
        SDL_SetRenderDrawColor(_renderer, _nextTargetClear.r, _nextTargetClear.g, _nextTargetClear.b, _nextTargetClear.a);
        SDL_RenderClear(_renderer);
        _nextTargetClear = kOpaqueBlack;
    }

    void SDLRendererBackend::UnsetRenderTarget() {
        Flush();
        if (_renderer && _currentTarget) {
            SDL_SetRenderTarget(_renderer, nullptr);
        }
        _currentTarget = nullptr;
    }

    void SDLRendererBackend::OnTargetDestroyed(SDLRenderTarget& target) {
        if (_currentTarget == &target) {
            UnsetRenderTarget();
        }
        const auto found = std::find(_targets.begin(), _targets.end(), &target);
        if (found != _targets.end()) {
            _targets.erase_unsorted(found);
        }
    }

    String SDLRendererBackend::GetNoGpuDeviceReason() const {
        return String("the SDL 2D renderer has no depth buffer and no shaders (use a renderer with a GPU device)");
    }

    float SDLRendererBackend::GetOutputWidth() const {
        int width = 0;
        int height = 0;
        if (_renderer) {
            SDL_GetCurrentRenderOutputSize(_renderer, &width, &height);
        }
        return static_cast<float>(width);
    }

    float SDLRendererBackend::GetOutputHeight() const {
        int width = 0;
        int height = 0;
        if (_renderer) {
            SDL_GetCurrentRenderOutputSize(_renderer, &width, &height);
        }
        return static_cast<float>(height);
    }

    void SDLRendererBackend::OnRenderPresent() {
        PresentFrame();
    }

    void SDLRendererBackend::PresentFrame() {
        BE_PROFILE_SCOPE("SDLRenderer::PresentFrame");
        Flush();  // before the capture reads the pixels and before the present
        _frameOpen = false;
        if (_renderer) {
            // The window is what is presented and what RequestCapture() reads: a pass left open on a target ends here
            UnsetRenderTarget();
            ServeCapture();  // the pixels have to be read before the present: after it the back buffer is undefined
            // The software renderer has no driver below: what SDL's rasterizer allocates stays in the frame's count
            const MemTagScope tag(_software ? AllocTracker::GetCurrentTag() : MemTag::Driver);
            SDL_RenderPresent(_renderer);
        }
    }

    void SDLRendererBackend::RequestCapture(CaptureCallback callback) {
        SupersedeCapture();
        _captureCallback = std::move(callback);
    }

    void SDLRendererBackend::RequestTargetCapture(IntrusivePtr<IRenderTarget> target, CaptureCallback callback) {
        SupersedeCapture();
        if (!callback) {
            return;
        }
        const auto* sdlTarget = dynamic_cast<const SDLRenderTarget*>(target.Get());
        if (!sdlTarget || sdlTarget->_owner != this) {  // a destroyed renderer has taken itself out of its targets
            callback(std::unexpected(String("the capture needs a live render target of this renderer")));
            return;
        }
        _captureTarget = std::move(target);
        _captureCallback = std::move(callback);
    }

    void SDLRendererBackend::SupersedeCapture() {
        _captureTarget = nullptr;
        if (_captureCallback) {
            CaptureCallback superseded = std::move(_captureCallback);
            superseded(std::unexpected(String("the capture was replaced by a newer request")));
        }
    }

    void SDLRendererBackend::ServeCapture() {
        BE_PROFILE_SCOPE("SDLRenderer::ServeCapture");
        if (!_captureCallback) {
            return;
        }
        CaptureCallback callback = std::move(_captureCallback);
        const IntrusivePtr<IRenderTarget> target = std::move(_captureTarget);
        callback(target ? ReadTargetPixels(*target) : ReadBoundPixels(_renderer));
    }

    CaptureResult SDLRendererBackend::ReadTargetPixels(const IRenderTarget& target) {
        SDL_Texture* handle = static_cast<const SDLRenderTarget&>(target).GetSDLTexture();
        // Null after a device reset that could not make the target again
        if (!handle || !SDL_SetRenderTarget(_renderer, handle)) {
            return std::unexpected(Format("cannot bind the render target to read it: {}", handle ? SDL_GetError() : "it has no texture"));
        }
        CaptureResult result = ReadBoundPixels(_renderer);
        SDL_SetRenderTarget(_renderer, nullptr);
        return result;
    }

    void SDLRendererBackend::OnImGuiInit() {
        if (!_renderer) {
            return;
        }
        const auto& window = CoreManager::GetMainWindow();
        if (!window) {
            return;
        }
        auto* sdlWindow = dynamic_cast<SDLMainWindow*>(window.Get());
        if (!sdlWindow) {
            return;
        }
        ImGui_ImplSDL3_InitForSDLRenderer(sdlWindow->GetSDLWindow(), _renderer);
        ImGui_ImplSDLRenderer3_Init(_renderer);
    }

    void SDLRendererBackend::OnImGuiShutdown() {
        ImGui_ImplSDLRenderer3_Shutdown();
    }

    void SDLRendererBackend::OnImGuiNewFrame() {
        ImGui_ImplSDL3_NewFrame();
        ImGui_ImplSDLRenderer3_NewFrame();
    }

    void SDLRendererBackend::OnImGuiRender() {
        BE_PROFILE_SCOPE("SDLRenderer::ImGuiRender");
        if (ImDrawData* data = ImGui::GetDrawData()) {
            DrawImGui(*data);
        }
    }

    void SDLRendererBackend::DrawImGui(ImDrawData& data) {
        Flush();
        if (!_renderer) {
            return;
        }
        // ImGui's backend leaves the vertices in window units and expects SDL to scale them: without this a high density window shows ImGui in a corner
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        SDL_GetRenderScale(_renderer, &scaleX, &scaleY);
        SDL_SetRenderScale(_renderer, data.FramebufferScale.x, data.FramebufferScale.y);
        ImGui_ImplSDLRenderer3_RenderDrawData(&data, _renderer);
        SDL_SetRenderScale(_renderer, scaleX, scaleY);
    }

}  // namespace BECore
