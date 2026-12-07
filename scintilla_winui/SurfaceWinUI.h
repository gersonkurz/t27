#pragma once

#include <d2d1_1.h>
#include <d3d11_1.h>
#include <dwrite_1.h>
#include <wrl/client.h>

namespace Scintilla::Internal
{
    bool LoadD2DWinUI() noexcept;
    ID2D1Factory1 *GetD2DFactoryWinUI() noexcept;
    IDWriteFactory1 *GetDWriteFactoryWinUI() noexcept;
    HRESULT CreateD3D11DeviceWinUI(Microsoft::WRL::ComPtr<ID3D11Device1> &device) noexcept;
}
