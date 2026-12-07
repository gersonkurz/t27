#include "SwapChainRenderer.h"
#include "SurfaceWinUI.h"
#include "PerfLog.h"

#include <algorithm>
#include <cmath>
#include <microsoft.ui.xaml.media.dxinterop.h>

using Microsoft::WRL::ComPtr;

namespace Scintilla::Internal
{
    SwapChainRenderer::SwapChainRenderer() noexcept = default;

    SwapChainRenderer::~SwapChainRenderer() noexcept
    {
        DetachPanel();
    }

    int SwapChainRenderer::Dpi() const noexcept
    {
        return std::max(96, static_cast<int>(std::lround(96.0f * m_scaleX)));
    }

    bool SwapChainRenderer::AttachPanel(IUnknown *swapChainPanel) noexcept
    {
        DetachPanel();
        if (!swapChainPanel)
        {
            return false;
        }
        if (FAILED(swapChainPanel->QueryInterface(IID_PPV_ARGS(m_panelNative.ReleaseAndGetAddressOf()))))
        {
            return false;
        }
        return CreateDeviceResources();
    }

    void SwapChainRenderer::DetachPanel() noexcept
    {
        if (m_panelNative)
        {
            m_panelNative->SetSwapChain(nullptr);
        }
        ReleaseSwapChainResources();
        m_d2dContext.Reset();
        m_d2dDevice.Reset();
        m_d3dDevice.Reset();
        m_panelNative.Reset();
    }

    bool SwapChainRenderer::CreateDeviceResources() noexcept
    {
        if (m_d3dDevice && m_d2dDevice && m_d2dContext)
        {
            return true;
        }

        if (!LoadD2DWinUI())
        {
            return false;
        }
        ID2D1Factory1 *d2dFactory = GetD2DFactoryWinUI();
        if (!d2dFactory)
        {
            return false;
        }

        if (FAILED(CreateD3D11DeviceWinUI(m_d3dDevice)) || !m_d3dDevice)
        {
            return false;
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        if (FAILED(m_d3dDevice.As(&dxgiDevice)) || !dxgiDevice)
        {
            return false;
        }

        if (FAILED(d2dFactory->CreateDevice(dxgiDevice.Get(), m_d2dDevice.ReleaseAndGetAddressOf())) || !m_d2dDevice)
        {
            return false;
        }

        if (FAILED(m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, m_d2dContext.ReleaseAndGetAddressOf())) ||
            !m_d2dContext)
        {
            return false;
        }

        return true;
    }

    bool SwapChainRenderer::Resize(float widthDips, float heightDips, float scaleX, float scaleY) noexcept
    {
        if (widthDips <= 0.0f || heightDips <= 0.0f)
        {
            return false;
        }
        scaleX = std::max(0.25f, scaleX);
        scaleY = std::max(0.25f, scaleY);

        const UINT32 newPixelW = std::max<UINT32>(1u, static_cast<UINT32>(std::lround(widthDips * scaleX)));
        const UINT32 newPixelH = std::max<UINT32>(1u, static_cast<UINT32>(std::lround(heightDips * scaleY)));

        const bool sizeChanged = (newPixelW != m_pixelWidth || newPixelH != m_pixelHeight);
        const bool scaleChanged = (std::fabs(scaleX - m_scaleX) > 0.001f || std::fabs(scaleY - m_scaleY) > 0.001f);

        m_widthDips = widthDips;
        m_heightDips = heightDips;
        m_scaleX = scaleX;
        m_scaleY = scaleY;
        m_pixelWidth = newPixelW;
        m_pixelHeight = newPixelH;

        if (!m_panelNative)
        {
            return false;
        }
        if (!CreateDeviceResources())
        {
            return false;
        }

        if (!m_swapChain || sizeChanged)
        {
            const ScintillaWinUI::PerfTimer pt;
            const bool existed = (m_swapChain != nullptr);
            if (!CreateOrResizeSwapChain())
            {
                return false;
            }
            ScintillaWinUI::PerfLogf(
                "SWAPCHAIN_%s dips=%.1fx%.1f scale=%.2fx%.2f pix=%ux%u elapsed=%.3fms",
                existed ? "RESIZE" : "CREATE",
                widthDips, heightDips, scaleX, scaleY, newPixelW, newPixelH, pt.ElapsedMs());
        }
        else if (scaleChanged)
        {
            UpdateSwapChainScale();
            if (m_d2dContext)
            {
                m_d2dContext->SetDpi(96.0f * m_scaleX, 96.0f * m_scaleY);
            }
            m_needsFullPresent = true;
        }

        return IsReady();
    }

    bool SwapChainRenderer::CreateOrResizeSwapChain() noexcept
    {
        if (!m_d3dDevice || !m_d2dContext || !m_panelNative)
        {
            return false;
        }

        if (m_swapChain)
        {
            m_d2dContext->SetTarget(nullptr);
            m_targetBitmap.Reset();

            const HRESULT hr = m_swapChain->ResizeBuffers(
                2,
                m_pixelWidth,
                m_pixelHeight,
                DXGI_FORMAT_B8G8R8A8_UNORM,
                0);
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
            {
                HandleDeviceLost();
                return CreateOrResizeSwapChain();
            }
            if (FAILED(hr))
            {
                return false;
            }
        }
        else
        {
            ComPtr<IDXGIDevice> dxgiDevice;
            if (FAILED(m_d3dDevice.As(&dxgiDevice)))
            {
                return false;
            }
            ComPtr<IDXGIAdapter> dxgiAdapter;
            if (FAILED(dxgiDevice->GetAdapter(dxgiAdapter.GetAddressOf())))
            {
                return false;
            }
            ComPtr<IDXGIFactory2> dxgiFactory;
            if (FAILED(dxgiAdapter->GetParent(IID_PPV_ARGS(dxgiFactory.GetAddressOf()))))
            {
                return false;
            }

            DXGI_SWAP_CHAIN_DESC1 desc{};
            desc.Width = m_pixelWidth;
            desc.Height = m_pixelHeight;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.Stereo = FALSE;
            desc.SampleDesc.Count = 1;
            desc.SampleDesc.Quality = 0;
            desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            desc.BufferCount = 2;
            desc.Scaling = DXGI_SCALING_STRETCH;
            desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

            const HRESULT hr = dxgiFactory->CreateSwapChainForComposition(
                m_d3dDevice.Get(),
                &desc,
                nullptr,
                m_swapChain.ReleaseAndGetAddressOf());
            if (FAILED(hr) || !m_swapChain)
            {
                return false;
            }

            if (FAILED(m_panelNative->SetSwapChain(m_swapChain.Get())))
            {
                m_swapChain.Reset();
                return false;
            }
        }

        UpdateSwapChainScale();
        m_needsFullPresent = true;
        return CreateTargetBitmap();
    }

    void SwapChainRenderer::UpdateSwapChainScale() noexcept
    {
        if (!m_swapChain)
        {
            return;
        }
        ComPtr<IDXGISwapChain2> swapChain2;
        if (SUCCEEDED(m_swapChain.As(&swapChain2)) && swapChain2)
        {
            DXGI_MATRIX_3X2_F matrix{};
            matrix._11 = 1.0f / m_scaleX;
            matrix._22 = 1.0f / m_scaleY;
            swapChain2->SetMatrixTransform(&matrix);
        }
    }

    bool SwapChainRenderer::CreateTargetBitmap() noexcept
    {
        if (!m_swapChain || !m_d2dContext)
        {
            return false;
        }

        ComPtr<IDXGISurface> backBuffer;
        if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf()))) || !backBuffer)
        {
            return false;
        }

        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f * m_scaleX,
            96.0f * m_scaleY);

        if (FAILED(m_d2dContext->CreateBitmapFromDxgiSurface(
                backBuffer.Get(),
                &props,
                m_targetBitmap.ReleaseAndGetAddressOf())) ||
            !m_targetBitmap)
        {
            return false;
        }

        m_d2dContext->SetTarget(m_targetBitmap.Get());
        m_d2dContext->SetDpi(96.0f * m_scaleX, 96.0f * m_scaleY);
        return true;
    }

    ID2D1DeviceContext *SwapChainRenderer::BeginDraw() noexcept
    {
        if (!IsReady())
        {
            return nullptr;
        }
        m_d2dContext->BeginDraw();
        m_d2dContext->SetTransform(D2D1::Matrix3x2F::Identity());
        return m_d2dContext.Get();
    }

    bool SwapChainRenderer::EndDrawAndPresent(std::optional<D2D1_RECT_F> dirtyRectDips) noexcept
    {
        if (!IsReady() || !m_swapChain)
        {
            return false;
        }

        const ScintillaWinUI::PerfTimer ptEnd;
        HRESULT hr = m_d2dContext->EndDraw();
        const double endDrawMs = ptEnd.ElapsedMs();
        if (hr == D2DERR_RECREATE_TARGET)
        {
            ScintillaWinUI::PerfLogf("ENDDRAW D2DERR_RECREATE_TARGET");
            HandleDeviceLost();
            return false;
        }
        if (FAILED(hr))
        {
            ScintillaWinUI::PerfLogf("ENDDRAW FAILED hr=0x%08lX", static_cast<unsigned long>(hr));
            return false;
        }

        // Always present full frame on FLIP_SEQUENTIAL to prevent alternating backbuffer flicker.
        DXGI_PRESENT_PARAMETERS params{};
        (void)dirtyRectDips;

        const ScintillaWinUI::PerfTimer ptPres;
        hr = m_swapChain->Present1(0, 0, &params);
        const double presentMs = ptPres.ElapsedMs();
        if (ScintillaWinUI::IsPerfLogEnabled())
        {
            ScintillaWinUI::PerfLogf("D2D_END=%.3fms DXGI_PRESENT=%.3fms hr=0x%08lX", endDrawMs, presentMs, static_cast<unsigned long>(hr));
        }
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        {
            HandleDeviceLost();
            return false;
        }

        m_needsFullPresent = false;
        return SUCCEEDED(hr);
    }

    void SwapChainRenderer::ReleaseSwapChainResources() noexcept
    {
        if (m_d2dContext)
        {
            m_d2dContext->SetTarget(nullptr);
        }
        m_targetBitmap.Reset();
        m_swapChain.Reset();
        m_needsFullPresent = true;
    }

    void SwapChainRenderer::HandleDeviceLost() noexcept
    {
        if (m_panelNative)
        {
            m_panelNative->SetSwapChain(nullptr);
        }
        ReleaseSwapChainResources();
        m_d2dContext.Reset();
        m_d2dDevice.Reset();
        m_d3dDevice.Reset();

        if (CreateDeviceResources() && m_pixelWidth > 0 && m_pixelHeight > 0)
        {
            CreateOrResizeSwapChain();
        }
    }
}
