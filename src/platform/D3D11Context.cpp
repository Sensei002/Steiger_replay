// ---------------------------------------------------------------------------
// D3D11Context.cpp — concrete shared D3D11 device.
//
// Strategy:
//   * Enumerate DXGI adapters and prefer NVIDIA (vendor id 0x10DE) so the
//     same physical GPU runs WGC capture, the texture pool, and NVENC. This
//     eliminates cross-GPU copies on Optimus/hybrid laptops.
//   * Create the device with BGRA_SUPPORT — required by Direct2D and by
//     WGC's Direct3D11CaptureFramePool.
//   * Mark the device multi-thread protected so the WGC worker, encoder
//     thread, and clip writer can safely share ID3D11DeviceContext.
//   * Feature level 11.0 is the GTX 950 baseline; 11.1 is allowed if the
//     driver advertises it but never required.
// ---------------------------------------------------------------------------

#include "D3D11Context.h"

#include <d3d11.h>
#include <d3d10_1.h>         // ID3D10Multithread (must precede d3d10.h)
#include <d3d10.h>
#include <dxgi1_3.h>
#include <wrl/client.h>

#include <iterator>

namespace steiger
{

namespace
{
constexpr UINT kNvidiaVendorId = 0x10DE;
} // namespace

bool D3D11Context::create()
{
    using Microsoft::WRL::ComPtr;

    ComPtr<IDXGIFactory2> factory;
    if (FAILED(::CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))))
        return false;

    // -------------------------------------------------------------------
    // Adapter selection: scan all hardware adapters, remember the first
    // non-software one as a fallback, and break early on the first NVIDIA
    // adapter we find. We never select WARP — software rendering can't run
    // NVENC and can't keep up with 1080p60 capture on the target CPU.
    // -------------------------------------------------------------------
    ComPtr<IDXGIAdapter1> chosen;
    bool foundNvidia = false;

    for (UINT i = 0; ; ++i)
    {
        ComPtr<IDXGIAdapter1> adapter;
        if (factory->EnumAdapters1(i, adapter.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
            break;

        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter->GetDesc1(&desc)))
            continue;
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            continue;

        if (!chosen)
            chosen = adapter;

        if (desc.VendorId == kNvidiaVendorId)
        {
            chosen = adapter;
            foundNvidia = true;
            break;
        }
    }

    if (!chosen)
        return false;

    // -------------------------------------------------------------------
    // Device creation.
    // -------------------------------------------------------------------
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    constexpr D3D_FEATURE_LEVEL kLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
    };

    D3D_FEATURE_LEVEL achieved{};
    HRESULT hr = ::D3D11CreateDevice(
        chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags,
        kLevels, static_cast<UINT>(std::size(kLevels)), D3D11_SDK_VERSION,
        device_.GetAddressOf(), &achieved, context_.GetAddressOf());

    // Some drivers reject the DEBUG flag without the SDK layers installed —
    // retry once without it before giving up.
    if (FAILED(hr) && (flags & D3D11_CREATE_DEVICE_DEBUG))
    {
        flags &= ~D3D11_CREATE_DEVICE_DEBUG;
        hr = ::D3D11CreateDevice(
            chosen.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags,
            kLevels, static_cast<UINT>(std::size(kLevels)), D3D11_SDK_VERSION,
            device_.GetAddressOf(), &achieved, context_.GetAddressOf());
    }

    if (FAILED(hr))
        return false;

    // -------------------------------------------------------------------
    // Multi-thread protection. ID3D11DeviceContext is not thread-safe by
    // default. Capture, encoder, and clip writer all share this device.
    // -------------------------------------------------------------------
    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(device_.As(&mt)))
        mt->SetMultithreadProtected(TRUE);

    adapter_  = chosen;
    isNvidia_ = foundNvidia;
    return true;
}

} // namespace steiger
