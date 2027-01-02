#include "RemoteContent.h"

#include <BECore/Config/XmlDocument.h>
#include <BECore/File/File.h>
#include <BECore/File/Path.h>
#include <BECore/FileSystem/FileSystem.h>
#include <BECore/FileSystem/MountPoints.h>
#include <BECore/Resource/DataTexturePath.h>
#include <EASTL/algorithm.h>
#include <TaskSystem/TaskManager.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>
#include <emscripten/threading.h>

// The JavaScript of EM_ASM calls this runtime function; EM_ASM code does not pull it in by itself
EM_JS_DEPS(bagi_remote_content, "$UTF8ToString");
#endif

namespace BECore {

    namespace {

        constexpr StringView kIndexRoot = "streamed";
        constexpr StringView kFileElement = "file";
        constexpr StringView kNodeElement = "node";
        constexpr StringView kPathAttribute = "path";
        constexpr StringView kRootAttribute = "root";
        constexpr StringView kUrlAttribute = "url";
        constexpr StringView kSizeAttribute = "size";
        constexpr StringView kRefAttribute = "ref";

        // What goes with a picture and with a config file: the cooked form that is read in its place
        constexpr StringView kCookedPictureExtension = ".ktx2";
        constexpr StringView kXmlExtension = ".xml";
        constexpr StringView kBinaryExtension = ".bin";

#ifdef __EMSCRIPTEN__
        // BE_WEB_STREAMED_INDEX of cmake/BagiWeb.cmake, which preloads it there
        constexpr StringView kIndexPath = "/bagi/streamed/index.xml";

        // The page's script and its file system live on the main thread
        void CheckOwner() {
            ASSERT(emscripten_is_main_browser_thread(), "The remote files are used off the main thread");
        }

        /// web/streamed.js behind the interface; its states are the numbers of RemoteState
        class WebRemoteBackend final : public IRemoteBackend {
        public:
            // The JavaScript of EM_ASM is stringized as it stands, so clang-format must not touch it (it splits === into == =)
            // clang-format off
            void Start(const String& path, const String& url, uint64_t size) override {
                CheckOwner();
                EM_ASM({
                    if (Module.bagiStreamed) {
                        Module.bagiStreamed.start(UTF8ToString($0), UTF8ToString($1), $2);
                    }
                }, path.c_str(), url.c_str(), static_cast<double>(size));
            }

            RemoteState GetState(const String& path) override {
                CheckOwner();
                const int state = EM_ASM_INT({
                    return Module.bagiStreamed ? Module.bagiStreamed.state(UTF8ToString($0)) : $1;
                }, path.c_str(), static_cast<int>(RemoteState::Failed));
                return static_cast<RemoteState>(state);
            }

            void Abort(const String& path) override {
                CheckOwner();
                EM_ASM({
                    if (Module.bagiStreamed) {
                        Module.bagiStreamed.abort(UTF8ToString($0));
                    }
                }, path.c_str());
            }

            void Remove(const String& path) override {
                CheckOwner();
                EM_ASM({
                    if (Module.bagiStreamed) {
                        Module.bagiStreamed.remove(UTF8ToString($0));
                    }
                }, path.c_str());
            }
            // clang-format on
        };
#endif

    }  // namespace

    RemoteFiles::~RemoteFiles() {
        for (const uint32_t file : _files) {
            _content.Release(file);
        }
    }

    void RemoteFiles::Add(PoolString path) {
        if (!_content.HasIndex()) {
            return;
        }
        const auto holdListed = [this](StringView text) {
            if (const Optional<PoolString> key = PoolString::Find(text)) {
                if (const auto it = _content._byPath.Find(*key); it != _content._byPath.end()) {
                    Hold(it->second);
                }
            }
        };
        const StringView text = TextureFilePath(path.ToStringView());  // the data texture of a picture reads the picture
        holdListed(text);
        holdListed(Format("{}{}", text, kCookedPictureExtension));
        const StringView config = MountPoints::config.View();
        if (text.starts_with(config) && text.substr(config.size()).starts_with('/') && text.ends_with(kXmlExtension)) {
            holdListed(Format("{}{}", text.substr(0, text.size() - kXmlExtension.size()), kBinaryExtension));
        }
    }

    void RemoteFiles::AddNode(PoolString ref) {
        if (const auto it = _content._nodes.Find(ref); it != _content._nodes.end()) {
            for (const uint32_t file : it->second) {
                Hold(file);
            }
        }
    }

    void RemoteFiles::Hold(uint32_t file) {
        if (eastl::find(_files.begin(), _files.end(), file) == _files.end()) {
            _files.push_back(file);
            _content.Acquire(file);
        }
    }

    RemoteState RemoteFiles::GetState() {
        RemoteState answer = RemoteState::Ready;
        for (const uint32_t file : _files) {
            const RemoteState state = _content.Poll(file);
            if (state == RemoteState::Failed) {
                return state;
            }
            if (state == RemoteState::Coming) {
                answer = state;
            }
        }
        return answer;
    }

    PoolString RemoteFiles::FindFailed() const {
        for (const uint32_t file : _files) {
            if (_content._files[file].state == RemoteState::Failed) {
                return _content._files[file].path;
            }
        }
        return {};
    }

    RemoteContent::RemoteContent() = default;
    RemoteContent::~RemoteContent() = default;

    void RemoteContent::Initialize() {
#ifdef __EMSCRIPTEN__
        const auto text = ReadTextFile(kIndexPath);
        if (!text) {
            return;  // a page with nothing streamed has no index
        }
        if (const auto loaded = LoadIndex(StringView(text->data(), text->size())); !loaded) {
            LOG_ERROR("Remote content: {}", loaded.error());
            return;
        }
        SetBackend(MakeUnique<WebRemoteBackend>());
#endif
    }

    std::expected<void, String> RemoteContent::LoadIndex(StringView xml) {
        ASSERT(eastl::all_of(_files.begin(), _files.end(), [](const File& file) { return file.users == 0; }), "The index is replaced while its files are held");
        _files.clear();
        _byPath.clear();
        _nodes.clear();
        _unused.clear();

        XmlDocument document;
        if (!document.LoadFromString(xml) || document.GetRoot().Name() != kIndexRoot) {
            return std::unexpected(String("the index of the streamed files is not one"));
        }
        for (const XmlNode element : document.GetRoot().Children()) {
            if (element.Name() == kFileElement) {
                const auto path = element.GetAttribute(kPathAttribute);
                const auto root = element.GetAttribute(kRootAttribute);
                const auto url = element.GetAttribute(kUrlAttribute);
                const auto size = element.ParseAttribute<uint64_t>(kSizeAttribute);
                if (!path || !root || !url || !size || !IsConfinedVirtualPath(*path)) {
                    return std::unexpected(String("a file of the index of the streamed files is not whole"));
                }
                File file;
                file.path = PoolString::Intern(*path);
                file.realPath = Format("{}/{}", *root, *path);
                file.url = String(url->data(), url->size());
                file.size = *size;
                if (const auto made = CreateDirectories(PathParent(StringView(file.realPath.data(), file.realPath.size()))); !made) {
                    return std::unexpected(made.error());
                }
                _byPath[file.path] = static_cast<uint32_t>(_files.size());
                _files.push_back(eastl::move(file));
            } else if (element.Name() == kNodeElement) {
                const auto ref = element.GetAttribute(kRefAttribute);
                if (!ref) {
                    return std::unexpected(String("a node file of the index of the streamed files has no name"));
                }
                Vector<uint32_t>& files = _nodes[PoolString::Intern(*ref)];
                for (const XmlNode needed : element.Children()) {
                    const auto path = needed.GetAttribute(kPathAttribute);
                    const auto it = path ? _byPath.Find(PoolString::Intern(*path)) : _byPath.end();
                    if (it == _byPath.end()) {
                        return std::unexpected(Format("the node file '{}' of the index of the streamed files needs a file it does not list", *ref));
                    }
                    files.push_back(it->second);
                }
            }
        }
        _unused.reserve(_files.size());
        return {};
    }

    void RemoteContent::SetBackend(UniquePtr<IRemoteBackend> backend) {
        _backend = eastl::move(backend);
    }

    bool RemoteContent::IsNodeThere(PoolString ref) const {
        const auto it = _nodes.Find(ref);
        return it == _nodes.end() || eastl::all_of(it->second.begin(), it->second.end(), [this](uint32_t file) { return _files[file].state == RemoteState::Ready; });
    }

    IntrusivePtr<RemoteFiles> RemoteContent::MakeHold() {
        return New<RemoteFiles>(*this);
    }

    void RemoteContent::Update(bool loadsIdle) {
        if (!loadsIdle || _unused.empty()) {
            return;
        }
        for (const uint32_t index : _unused) {
            File& file = _files[index];
            // It may have found a holder again, or be listed twice
            if (file.users == 0 && file.state) {
                _backend->Remove(file.realPath);
                file.state.reset();
            }
        }
        _unused.clear();
    }

    void RemoteContent::Acquire(uint32_t index) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "RemoteContent is main-thread only");
        File& file = _files[index];
        ++file.users;
        if (file.state) {
            return;
        }
        if (!_backend) {
            file.state = RemoteState::Failed;
            return;
        }
        file.state = RemoteState::Coming;
        _backend->Start(file.realPath, file.url, file.size);
    }

    void RemoteContent::Release(uint32_t index) {
        ASSERT(TaskManager::GetInstance().IsMainThread(), "RemoteContent is main-thread only");
        File& file = _files[index];
        ASSERT(file.users > 0, "a file is released by nobody who holds it");
        if (--file.users > 0) {
            return;
        }
        if (Poll(index) == RemoteState::Ready) {
            _unused.push_back(index);
            return;
        }
        if (_backend) {
            _backend->Abort(file.realPath);
        }
        file.state.reset();  // the next holder asks again
    }

    RemoteState RemoteContent::Poll(uint32_t index) {
        File& file = _files[index];
        ASSERT(file.state.has_value(), "a file that was not asked for is polled");
        if (*file.state == RemoteState::Coming && _backend) {
            file.state = _backend->GetState(file.realPath);
        }
        return *file.state;
    }

}  // namespace BECore
