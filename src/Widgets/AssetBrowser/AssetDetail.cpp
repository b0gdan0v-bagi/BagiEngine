#include "AssetDetail.h"

namespace BECore {

    AssetDetailViewHandle::~AssetDetailViewHandle() {
        Reset();
    }

    AssetDetailViewHandle::AssetDetailViewHandle(AssetDetailViewHandle&& other) noexcept : _token(other._token) {
        other._token = 0;
    }

    AssetDetailViewHandle& AssetDetailViewHandle::operator=(AssetDetailViewHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            _token = other._token;
            other._token = 0;
        }
        return *this;
    }

    void AssetDetailViewHandle::Reset() {
        if (_token != 0) {
            // The registry may be gone already (a test destroys it); there is then nothing to unregister
            if (AssetDetailViewRegistry::IsInstanceCreated()) {
                AssetDetailViewRegistry::GetInstance().Unregister(_token);
            }
            _token = 0;
        }
    }

    AssetDetailViewHandle AssetDetailViewRegistry::Register(IAssetDetailView& view) {
        _view = &view;
        _token = _nextToken++;
        return AssetDetailViewHandle(_token);
    }

    void AssetDetailViewRegistry::Unregister(uint64_t token) {
        if (token == _token) {
            _view = nullptr;
            _token = 0;
        }
    }

}  // namespace BECore
