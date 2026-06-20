// ---------------------------------------------------------------------------
// D3D11Context — owns the single ID3D11Device/Context the app uses.
//
// Both the capture source and the encoder reference the same device so frames
// stay GPU-resident. Sharing the device is what eliminates the texture copy
// that would otherwise happen between WGC and NVENC.
//
// The implementation (Phase 2) creates the device with:
//   * D3D_FEATURE_LEVEL_11_0 (GTX 950 baseline)
//   * BGRA support (required for WGC interop)
//   * No debug layer in Release
// ---------------------------------------------------------------------------

#pragma once

#include <cstdint>
#include <wrl/client.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGIAdapter1;

namespace steiger
{

class D3D11Context
{
public:
    D3D11Context()  = default;
    ~D3D11Context() = default;

    D3D11Context(const D3D11Context&)            = delete;
    D3D11Context& operator=(const D3D11Context&) = delete;

    // Picks the first NVIDIA adapter (so NVENC initialization later picks
    // the same one). Falls back to default adapter when no NVIDIA GPU is
    // present — at which point the app shows the "no NVENC GPU" error and
    // exits gracefully.
    [[nodiscard]] bool create();

    [[nodiscard]] ID3D11Device*        device()  const noexcept { return device_.Get();  }
    [[nodiscard]] ID3D11DeviceContext* context() const noexcept { return context_.Get(); }
    [[nodiscard]] IDXGIAdapter1*       adapter() const noexcept { return adapter_.Get(); }

    [[nodiscard]] bool isNvidiaGpu() const noexcept { return isNvidia_; }

private:
    Microsoft::WRL::ComPtr<ID3D11Device>        device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGIAdapter1>       adapter_;
    bool                                        isNvidia_ = false;
};

} // namespace steiger
