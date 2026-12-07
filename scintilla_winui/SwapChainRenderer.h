#pragma once

#include <d2d1_1.h>
#include <d3d11_1.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <optional>

struct ISwapChainPanelNative;

namespace Scintilla::Internal
{
    class SwapChainRenderer
    {
    public:
        SwapChainRenderer() noexcept;
        ~SwapChainRenderer() noexcept;

        SwapChainRenderer(const SwapChainRenderer &) = delete;
        SwapChainRenderer &operator=(const SwapChainRenderer &) = delete;

        bool AttachPanel(IUnknown *swapChainPanel) noexcept;
        void DetachPanel() noexcept;

        bool Resize(float widthDips, float heightDips, float scaleX, float scaleY) noexcept;

        ID2D1DeviceContext *BeginDraw() noexcept;
        // Returns false if device was lost and resources were recreated (caller should repaint full viewport).
        bool EndDrawAndPresent(std::optional<D2D1_RECT_F> dirtyRectDips) noexcept;

        bool IsReady() const noexcept { return m_d2dContext != nullptr && m_targetBitmap != nullptr; }
        float WidthDips() const noexcept { return m_widthDips; }
        float HeightDips() const noexcept { return m_heightDips; }
        float ScaleX() const noexcept { return m_scaleX; }
        float ScaleY() const noexcept { return m_scaleY; }
        int Dpi() const noexcept;

    private:
        bool CreateDeviceResources() noexcept;
        bool CreateOrResizeSwapChain() noexcept;
        bool CreateTargetBitmap() noexcept;
        void UpdateSwapChainScale() noexcept;
        void ReleaseSwapChainResources() noexcept;
        void HandleDeviceLost() noexcept;

        Microsoft::WRL::ComPtr<ISwapChainPanelNative> m_panelNative;
        Microsoft::WRL::ComPtr<ID3D11Device1> m_d3dDevice;
        Microsoft::WRL::ComPtr<ID2D1Device> m_d2dDevice;
        Microsoft::WRL::ComPtr<ID2D1DeviceContext> m_d2dContext;
        Microsoft::WRL::ComPtr<IDXGISwapChain1> m_swapChain;
        Microsoft::WRL::ComPtr<ID2D1Bitmap1> m_targetBitmap;

        float m_widthDips = 0.0f;
        float m_heightDips = 0.0f;
        float m_scaleX = 1.0f;
        float m_scaleY = 1.0f;
        UINT32 m_pixelWidth = 0;
        UINT32 m_pixelHeight = 0;
        bool m_needsFullPresent = true;
    };
}
