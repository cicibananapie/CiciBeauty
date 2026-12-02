// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
#include "dxgiutils.h"
#include <cstring>

namespace cici {
bool getAdapterLuid(ID3D11Device* device, uint64_t& luid) {
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) ||
        FAILED(dxgiDevice->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&desc))) {
        return false;
    }
    static_assert(sizeof(luid) == sizeof(desc.AdapterLuid));
    std::memcpy(&luid, &desc.AdapterLuid, sizeof(luid));
    return true;
}

bool findAdapterByLuid(uint64_t luid, Microsoft::WRL::ComPtr<IDXGIAdapter1>& adapter, uint32_t& index) {
    adapter.Reset();
    Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        return false;
    }
    for (UINT i = 0;; ++i) {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> candidate;
        if (factory->EnumAdapters1(i, &candidate) != S_OK) {
            return false;
        }
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(candidate->GetDesc1(&desc))) {
            return false;
        }
        uint64_t candidateLuid = 0;
        std::memcpy(&candidateLuid, &desc.AdapterLuid, sizeof(candidateLuid));
        if (candidateLuid == luid) {
            adapter = candidate;
            index = i;
            return true;
        }
    }
}
} // namespace cici
