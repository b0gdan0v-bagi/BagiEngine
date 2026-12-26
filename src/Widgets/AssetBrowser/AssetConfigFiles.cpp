#include "AssetConfigFiles.h"

namespace BECore {

    AssetConfigFilesHandle::~AssetConfigFilesHandle() {
        Reset();
    }

    AssetConfigFilesHandle::AssetConfigFilesHandle(AssetConfigFilesHandle&& other) noexcept : _token(other._token) {
        other._token = 0;
    }

    AssetConfigFilesHandle& AssetConfigFilesHandle::operator=(AssetConfigFilesHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = other._token;
            other._token = 0;
        }
        return *this;
    }

    void AssetConfigFilesHandle::Reset() {
        if (_token != 0) {
            // The registry may be gone already (a test destroys it)
            if (AssetConfigFilesRegistry::IsInstanceCreated()) {
                AssetConfigFilesRegistry::GetInstance().Unregister(_token);
            }
            _token = 0;
        }
    }

    AssetConfigFilesHandle AssetConfigFilesRegistry::Register(const IAssetConfigFiles& files) {
        _files = &files;
        _token = _nextToken++;
        return AssetConfigFilesHandle(_token);
    }

    void AssetConfigFilesRegistry::Unregister(uint64_t token) {
        if (token == _token) {
            _files = nullptr;
            _token = 0;
        }
    }

}  // namespace BECore
