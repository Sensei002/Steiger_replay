// ---------------------------------------------------------------------------
// CaptureSourceFactory.cpp
// ---------------------------------------------------------------------------

#include "CaptureSourceFactory.h"

#include "DxgiCaptureSource.h"
#include "WgcCaptureSource.h"

namespace steiger
{

std::unique_ptr<ICaptureSource>
createCaptureSource(D3D11Context& ctx, CapturePreference pref)
{
    switch (pref)
    {
        case CapturePreference::ForceWgc:
            return std::make_unique<WgcCaptureSource>(ctx);

        case CapturePreference::ForceDxgi:
            return std::make_unique<DxgiCaptureSource>(ctx);

        case CapturePreference::Auto:
        default:
            if (WgcCaptureSource::isSupportedOnThisSystem())
                return std::make_unique<WgcCaptureSource>(ctx);
            return std::make_unique<DxgiCaptureSource>(ctx);
    }
}

} // namespace steiger
