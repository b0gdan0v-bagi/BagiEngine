#pragma once

#include <BECore/FileSystem/RemoteContent.h>
#include <BECore/Format/Format.h>
#include <Common/TestFiles.h>

namespace BECore::Tests {

    /// The index `tools/web/streamed_split.py` writes for @p files below @p root; @p nodes is the `<node>` elements
    inline String MakeStreamedIndex(const Path& root, std::initializer_list<StringView> files, StringView nodes = {}) {
        String index = "<streamed>";
        for (const StringView path : files) {
            index += Format(R"(<file path="{}" root="{}" url="streamed/{}" size="1"/>)", path, root.View(), path);
        }
        index.append(nodes.data(), nodes.size());
        index += "</streamed>";
        return index;
    }

    /// A backend a test drives: what was started is on its way until Deliver() or Fail(). Files are named by their virtual paths
    class FakeRemoteBackend : public IRemoteBackend {
    public:
        void Start(const String& path, const String& /*url*/, uint64_t /*size*/) override {
            started.push_back(path);
            _downloads.push_back({path, RemoteState::Coming});
        }

        RemoteState GetState(const String& path) override {
            const Download* const download = Find(path);
            return download != nullptr ? download->state : RemoteState::Failed;
        }

        void Abort(const String& path) override {
            aborted.push_back(path);
            Forget(path);
        }

        void Remove(const String& path) override {
            removed.push_back(path);
            RemoveFileIfPresent(Path(path));
            Forget(path);
        }

        /// What the server answers for @p name; without it a delivered file holds one byte
        void Serve(StringView name, Vector<uint8_t> bytes) {
            _served.push_back({String(name.data(), name.size()), eastl::move(bytes)});
        }

        void Deliver(StringView name) {
            for (Download& download : _downloads) {
                if (Names(download.path, name) && download.state == RemoteState::Coming) {
                    Write(download);
                }
            }
        }

        void DeliverAll() {
            for (Download& download : _downloads) {
                if (download.state == RemoteState::Coming) {
                    Write(download);
                }
            }
        }

        void Fail(StringView name) {
            for (Download& download : _downloads) {
                if (Names(download.path, name)) {
                    download.state = RemoteState::Failed;
                }
            }
        }

        /// How often @p name was started
        [[nodiscard]] size_t CountStarted(StringView name) const {
            return Count(started, name);
        }

        [[nodiscard]] size_t CountRemoved(StringView name) const {
            return Count(removed, name);
        }

        Vector<String> started;
        Vector<String> aborted;
        Vector<String> removed;

    private:
        struct Download {
            String path;
            RemoteState state = RemoteState::Coming;
        };
        struct Served {
            String name;
            Vector<uint8_t> bytes;
        };

        static bool Names(const String& path, StringView name) {
            return StringView(path.data(), path.size()).ends_with(name);
        }

        static size_t Count(const Vector<String>& paths, StringView name) {
            size_t count = 0;
            for (const String& path : paths) {
                count += Names(path, name) ? 1 : 0;
            }
            return count;
        }

        void Write(Download& download) {
            download.state = RemoteState::Ready;
            const Vector<uint8_t> one(1, uint8_t{0});
            const Vector<uint8_t>* bytes = &one;
            for (const Served& served : _served) {
                if (Names(download.path, StringView(served.name.data(), served.name.size()))) {
                    bytes = &served.bytes;
                }
            }
            WriteFile(Path(download.path), StringView(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
        }

        Download* Find(const String& path) {
            for (Download& download : _downloads) {
                if (download.path == path) {
                    return &download;
                }
            }
            return nullptr;
        }

        void Forget(const String& path) {
            if (const Download* const download = Find(path)) {
                _downloads.erase(_downloads.begin() + (download - _downloads.data()));
            }
        }

        Vector<Download> _downloads;
        Vector<Served> _served;
    };

}  // namespace BECore::Tests
