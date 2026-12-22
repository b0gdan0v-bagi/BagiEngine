#pragma once

#include <BECore/Config/XmlConfig.h>
#include <BECore/PoolString/PoolString.h>
#include <BECore/RefCounted/IntrusivePtr.h>
#include <BECore/Reflection/ReflectionMarkers.h>
#include <BECore/Resource/IResource.h>
#include <BECore/Types/Types.h>
#include <BECore/UI/UIScreenContent.h>
#include <cstdint>

namespace BECore {

    /**
     * @brief A screen in a file of its own (`ui/hud.ui.xml`), loaded through ResourceManager like any other resource.
     *
     * The document keeps the parsed XML and nothing else. Every canvas that uses it builds its own elements with Instantiate(): the layout
     * results (`rect`, `active`) live in the elements, so two canvases must not share them. UICanvasComponent takes a document through its `source` field.
     *
     * Immutable after loading, safe to read from several threads.
     */
    class UIDocument : public IResource {
        BE_CLASS(UIDocument)
    public:
        UIDocument() : _config(XmlConfig::Create()) {}
        ~UIDocument() override = default;

        ResourceState GetState() const override;
        PoolString GetPath() const override;
        uint64_t GetMemoryUsage() const override;
        PoolString GetTypeName() const override;

        /**
         * @brief Builds new elements and variants from the file into @p content (replacing its lists).
         *
         * A part that cannot be read is logged with its attribute and line and left out or at its default, and the rest is still built.
         * @return true when the document is loaded and read without a single error
         */
        bool Instantiate(UIScreenContent& content) const;

        /// A `.ui.html` whose markup is not whole or that gives no element. It holds what could be read, which a first load shows and a reload refuses
        [[nodiscard]] bool IsBroken() const {
            return _broken;
        }

        /**
         * @brief Whether the document was compiled with a file that is @p path or lies below it: a style sheet a `.ui.html` links, also one that does not exist yet
         */
        [[nodiscard]] bool Links(StringView path) const;

        /// Whether both are loaded and hold the same XML, so a canvas built from the one already shows the other
        [[nodiscard]] bool HasSameContent(const UIDocument& other) const;

        [[nodiscard]] static IntrusivePtr<UIDocument> Create();

    private:
        friend class UIDocumentLoader;
        friend class UIWebDocumentLoader;

        void SetLoaded(PoolString path, XmlConfig config);
        void SetFailed(PoolString path);
        /// The joined paths of the files the compile asked for, before SetLoaded()
        void SetLinks(Vector<String> links);
        void SetBroken() {
            _broken = true;
        }

        /// The root element of the XML with no layout of its own
        [[nodiscard]] String GetContentText() const;

        Vector<String> _links;  ///< `String`: a loader runs on a pool thread
        PoolString _path;
        XmlConfig _config;
        ResourceState _state = ResourceState::Unloaded;
        bool _broken = false;
    };

}  // namespace BECore
