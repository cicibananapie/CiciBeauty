// SPDX-FileCopyrightText: BANANAPIE LIMITED
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace cici {
bool getAdapterLuid(ID3D11Device* device, uint64_t& luid);
bool findAdapterByLuid(uint64_t luid, Microsoft::WRL::ComPtr<IDXGIAdapter1>& adapter, uint32_t& index);
} // namespace cici
