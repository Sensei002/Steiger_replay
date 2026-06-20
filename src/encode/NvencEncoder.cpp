// ---------------------------------------------------------------------------
// NvencEncoder.cpp
//
// Pipeline overview
// -----------------
//
//   submitFrame(frame)                      output thread
//      │                                        │
//      │  1. Lookup/register input texture      │
//      │  2. Map input → NV_ENC_INPUT_PTR       │
//      │  3. Pick a free bitstream slot         │
//      │  4. NvEncEncodePicture (async + event) │
//      │  5. Queue slot index into inFlight_    │
//      │                                        ▼
//      │                                  Pop next slot from inFlight_
//      │                                  WaitForSingleObject(event)
//      │                                  NvEncLockBitstream + copy bytes
//      │                                  Acquire PacketPool slot
//      │                                  NvEncUnmapInputResource
//      │                                  PacketSink(packet)
//      │                                  Return bitstream slot to freeBs_
//      ▼
//
// Mutex discipline
// ----------------
// `apiMutex_` serializes every call into the NVENC function table — the
// encode session is documented as not thread-safe. submitFrame and the
// output thread both acquire it. Outside of that lock, the two threads
// synchronize on `queueCv_` / `queueMutex_` (the inFlight FIFO) and on
// `bsCv_` / `bsMutex_` (the free bitstream slot pool).
//
// Shutdown sequence (drains cleanly, no leaks):
//   1. running_ = false
//   2. queueCv_.notify_all() so the output thread can observe shutdown
//   3. Send NV_ENC_PIC_FLAG_EOS to flush remaining frames
//   4. Join output thread (it processes the EOS-flushed bitstreams)
//   5. Unmap any leftover inputs, unregister all inputs
//   6. Destroy bitstream buffers + their events
//   7. NvEncDestroyEncoder
//   8. FreeLibrary
// ---------------------------------------------------------------------------

#include "NvencEncoder.h"

#include "PacketPool.h"
#include "../core/ThreadName.h"
#include "../platform/WindowsUtils.h"

#include <Windows.h>
#include <d3d11.h>

#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

// nvEncodeAPI.h drags in stdint and a fair amount of NVENC types; isolated
// to the .cpp via the PImpl.
#include <nvEncodeAPI.h>

namespace steiger
{

namespace
{

// Loader bookkeeping ---------------------------------------------------------
constexpr const wchar_t* kNvencDll = L"nvEncodeAPI64.dll";

using PFN_NvEncodeAPICreateInstance =
    NVENCSTATUS (NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*);

// Maps the user-facing preset onto NVENC preset GUID + tuning info. The GUIDs
// come from the SDK header; we copy them rather than #defining for clarity.
struct PresetMapping
{
    GUID                preset;
    NV_ENC_TUNING_INFO  tuning;
};

[[nodiscard]] PresetMapping mapPreset(EncoderPreset p) noexcept
{
    switch (p)
    {
    case EncoderPreset::Performance:
        return { NV_ENC_PRESET_P1_GUID, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY };
    case EncoderPreset::Balanced:
        return { NV_ENC_PRESET_P4_GUID, NV_ENC_TUNING_INFO_LOW_LATENCY };
    case EncoderPreset::Quality:
    default:
        return { NV_ENC_PRESET_P7_GUID, NV_ENC_TUNING_INFO_LOW_LATENCY };
    }
}

[[nodiscard]] GUID mapCodec(EncoderCodec c) noexcept
{
    return (c == EncoderCodec::HEVC) ? NV_ENC_CODEC_HEVC_GUID
                                     : NV_ENC_CODEC_H264_GUID;
}

[[nodiscard]] NV_ENC_PARAMS_RC_MODE mapRateControl(RateControl rc) noexcept
{
    switch (rc)
    {
    case RateControl::ConstantBitrate: return NV_ENC_PARAMS_RC_CBR;
    case RateControl::VariableBitrate: return NV_ENC_PARAMS_RC_VBR;
    case RateControl::Constqp:         return NV_ENC_PARAMS_RC_CONSTQP;
    }
    return NV_ENC_PARAMS_RC_CBR;
}

} // namespace

// ===========================================================================
// PImpl
// ===========================================================================
struct NvencEncoder::Impl
{
    explicit Impl(PacketPool& pool) noexcept : packetPool(pool) {}

    PacketPool&                       packetPool;
    HMODULE                           dll      = nullptr;
    NV_ENCODE_API_FUNCTION_LIST       nvenc{};
    void*                             session  = nullptr;   // NV_ENC encoder session
    ID3D11Device*                     device   = nullptr;   // non-owning

    EncoderConfig                     cfg{};
    std::uint32_t                     width    = 0;
    std::uint32_t                     height   = 0;
    std::uint32_t                     fps      = 30;
    PacketSink                        sink;

    // ---- input registration cache ----
    struct RegisteredInput
    {
        ID3D11Texture2D* texture = nullptr;     // back-pointer for cache hit
        NV_ENC_REGISTERED_PTR registered = nullptr;
    };
    std::vector<RegisteredInput>      regInputs;            // ~ texture pool size

    // ---- output bitstream pool ----
    struct BitstreamSlot
    {
        NV_ENC_OUTPUT_PTR  output = nullptr;
        HANDLE             event  = nullptr;
    };
    std::vector<BitstreamSlot>        bsSlots;
    std::deque<std::uint32_t>         freeBs;               // indices into bsSlots
    std::mutex                        bsMutex;
    std::condition_variable           bsCv;

    // ---- in-flight FIFO consumed by the output thread ----
    struct InFlight
    {
        std::uint32_t          bsIndex  = 0;
        NV_ENC_INPUT_PTR       mapped   = nullptr;
        NV_ENC_REGISTERED_PTR  registered = nullptr;
        std::int64_t           ptsUsec  = 0;
        std::int64_t           dtsUsec  = 0;
        std::uint32_t          durationUsec = 0;
    };
    std::deque<InFlight>              inFlight;
    std::mutex                        queueMutex;
    std::condition_variable           queueCv;

    // Single lock around every NVENC API call (session is not thread-safe).
    std::mutex                        apiMutex;

    std::thread                       outputThread;
    std::atomic<bool>                 running{false};
    std::atomic<bool>                 forceIdr{false};
    std::uint64_t                     frameIndex = 0;

    // ---- internal helpers ----
    bool                              loadDll() noexcept;
    void                              unloadDll() noexcept;

    Result<void, EncoderError>        openSession() noexcept;
    Result<void, EncoderError>        configureSession() noexcept;
    Result<void, EncoderError>        allocateBitstreams(std::uint32_t count) noexcept;
    void                              destroyBitstreams() noexcept;
    void                              unregisterAllInputs() noexcept;
    void                              outputLoop() noexcept;
    void                              flushEos() noexcept;
    NV_ENC_REGISTERED_PTR             registerInput(ID3D11Texture2D* tex) noexcept;
};

// ---------------------------------------------------------------------------
// DLL load / unload
// ---------------------------------------------------------------------------
bool NvencEncoder::Impl::loadDll() noexcept
{
    dll = ::LoadLibraryW(kNvencDll);
    if (!dll) return false;

    auto create = reinterpret_cast<PFN_NvEncodeAPICreateInstance>(
        ::GetProcAddress(dll, "NvEncodeAPICreateInstance"));
    if (!create) { unloadDll(); return false; }

    std::memset(&nvenc, 0, sizeof(nvenc));
    nvenc.version = NV_ENCODE_API_FUNCTION_LIST_VER;
    if (create(&nvenc) != NV_ENC_SUCCESS) { unloadDll(); return false; }

    return true;
}

void NvencEncoder::Impl::unloadDll() noexcept
{
    if (dll) { ::FreeLibrary(dll); dll = nullptr; }
    std::memset(&nvenc, 0, sizeof(nvenc));
}

// ---------------------------------------------------------------------------
// Session lifecycle
// ---------------------------------------------------------------------------
Result<void, EncoderError> NvencEncoder::Impl::openSession() noexcept
{
    NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS p{};
    p.version       = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
    p.deviceType    = NV_ENC_DEVICE_TYPE_DIRECTX;
    p.device        = device;
    p.apiVersion    = NVENCAPI_VERSION;

    if (nvenc.nvEncOpenEncodeSessionEx(&p, &session) != NV_ENC_SUCCESS)
        return Result<void, EncoderError>::err(EncoderError::NvencUnavailable);

    return Result<void, EncoderError>::ok();
}

Result<void, EncoderError> NvencEncoder::Impl::configureSession() noexcept
{
    const GUID codec        = mapCodec(cfg.codec);
    const PresetMapping pm  = mapPreset(cfg.preset);

    NV_ENC_PRESET_CONFIG presetCfg{};
    presetCfg.version            = NV_ENC_PRESET_CONFIG_VER;
    presetCfg.presetCfg.version  = NV_ENC_CONFIG_VER;
    if (nvenc.nvEncGetEncodePresetConfigEx(session, codec, pm.preset,
                                           pm.tuning, &presetCfg) != NV_ENC_SUCCESS)
        return Result<void, EncoderError>::err(EncoderError::InternalFailure);

    NV_ENC_CONFIG encCfg = presetCfg.presetCfg;
    encCfg.version       = NV_ENC_CONFIG_VER;
    encCfg.gopLength     = cfg.gopLengthFrames ? cfg.gopLengthFrames : (fps * 2);
    encCfg.frameIntervalP = (cfg.bFrames == 0) ? 1 : (cfg.bFrames + 1);

    encCfg.rcParams.rateControlMode = mapRateControl(cfg.rateControl);
    encCfg.rcParams.averageBitRate  = cfg.bitrateKbps * 1000u;
    encCfg.rcParams.maxBitRate      =
        (cfg.rateControl == RateControl::VariableBitrate)
            ? cfg.bitrateKbps * 1500u   // VBR headroom: 1.5×
            : cfg.bitrateKbps * 1000u;
    encCfg.rcParams.vbvBufferSize   = cfg.bitrateKbps * 1000u;  // 1 second VBV
    encCfg.rcParams.vbvInitialDelay = encCfg.rcParams.vbvBufferSize;

    // Codec-specific knobs
    if (cfg.codec == EncoderCodec::H264)
    {
        auto& h264 = encCfg.encodeCodecConfig.h264Config;
        h264.idrPeriod        = encCfg.gopLength;
        h264.repeatSPSPPS     = 1;            // every IDR carries SPS/PPS
        h264.sliceMode        = 0;
        h264.sliceModeData    = 0;
        h264.outputAUD        = 1;
    }
    else
    {
        auto& hevc = encCfg.encodeCodecConfig.hevcConfig;
        hevc.idrPeriod        = encCfg.gopLength;
        hevc.repeatSPSPPS     = 1;
        hevc.outputAUD        = 1;
    }

    NV_ENC_INITIALIZE_PARAMS init{};
    init.version            = NV_ENC_INITIALIZE_PARAMS_VER;
    init.encodeGUID         = codec;
    init.presetGUID         = pm.preset;
    init.tuningInfo         = pm.tuning;
    init.encodeWidth        = width;
    init.encodeHeight       = height;
    init.darWidth           = width;
    init.darHeight          = height;
    init.frameRateNum       = fps;
    init.frameRateDen       = 1;
    init.enablePTD          = 1;          // let NVENC pick picture type
    init.reportSliceOffsets = 0;
    init.enableSubFrameWrite= 0;
    init.maxEncodeWidth     = width;
    init.maxEncodeHeight    = height;
    init.enableEncodeAsync  = 1;          // async mode — completion events
    init.encodeConfig       = &encCfg;

    if (nvenc.nvEncInitializeEncoder(session, &init) != NV_ENC_SUCCESS)
        return Result<void, EncoderError>::err(EncoderError::InternalFailure);

    return Result<void, EncoderError>::ok();
}

Result<void, EncoderError>
NvencEncoder::Impl::allocateBitstreams(std::uint32_t count) noexcept
{
    bsSlots.resize(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        NV_ENC_CREATE_BITSTREAM_BUFFER bb{};
        bb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        if (nvenc.nvEncCreateBitstreamBuffer(session, &bb) != NV_ENC_SUCCESS)
            return Result<void, EncoderError>::err(EncoderError::OutOfResources);
        bsSlots[i].output = bb.bitstreamBuffer;

        // Auto-reset event, initially non-signaled. Required for async mode.
        bsSlots[i].event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!bsSlots[i].event)
            return Result<void, EncoderError>::err(EncoderError::OutOfResources);

        NV_ENC_EVENT_PARAMS ev{};
        ev.version           = NV_ENC_EVENT_PARAMS_VER;
        ev.completionEvent   = bsSlots[i].event;
        if (nvenc.nvEncRegisterAsyncEvent(session, &ev) != NV_ENC_SUCCESS)
            return Result<void, EncoderError>::err(EncoderError::OutOfResources);

        freeBs.push_back(i);
    }
    return Result<void, EncoderError>::ok();
}

void NvencEncoder::Impl::destroyBitstreams() noexcept
{
    for (auto& slot : bsSlots)
    {
        if (slot.event)
        {
            NV_ENC_EVENT_PARAMS ev{};
            ev.version         = NV_ENC_EVENT_PARAMS_VER;
            ev.completionEvent = slot.event;
            if (session && nvenc.nvEncUnregisterAsyncEvent)
                nvenc.nvEncUnregisterAsyncEvent(session, &ev);
            ::CloseHandle(slot.event);
            slot.event = nullptr;
        }
        if (slot.output && session && nvenc.nvEncDestroyBitstreamBuffer)
        {
            nvenc.nvEncDestroyBitstreamBuffer(session, slot.output);
            slot.output = nullptr;
        }
    }
    bsSlots.clear();
    freeBs.clear();
}

void NvencEncoder::Impl::unregisterAllInputs() noexcept
{
    for (auto& ri : regInputs)
    {
        if (ri.registered && session && nvenc.nvEncUnregisterResource)
            nvenc.nvEncUnregisterResource(session, ri.registered);
    }
    regInputs.clear();
}

NV_ENC_REGISTERED_PTR
NvencEncoder::Impl::registerInput(ID3D11Texture2D* tex) noexcept
{
    // Linear scan — texture pool size is typically 3–4 entries.
    for (auto& ri : regInputs)
        if (ri.texture == tex) return ri.registered;

    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);

    NV_ENC_REGISTER_RESOURCE r{};
    r.version            = NV_ENC_REGISTER_RESOURCE_VER;
    r.resourceType       = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
    r.width              = desc.Width;
    r.height             = desc.Height;
    r.pitch              = 0;
    r.subResourceIndex   = 0;
    r.resourceToRegister = tex;
    r.bufferFormat       = NV_ENC_BUFFER_FORMAT_ARGB;       // BGRA8
    r.bufferUsage        = NV_ENC_INPUT_IMAGE;

    if (nvenc.nvEncRegisterResource(session, &r) != NV_ENC_SUCCESS)
        return nullptr;

    regInputs.push_back({ tex, r.registeredResource });
    return r.registeredResource;
}

// ---------------------------------------------------------------------------
// Output thread
// ---------------------------------------------------------------------------
void NvencEncoder::Impl::outputLoop() noexcept
{
    win::setCurrentThreadName(L"steiger.nvenc-out");

    while (true)
    {
        InFlight item{};

        // Wait for the next in-flight item.
        {
            std::unique_lock lk(queueMutex);
            queueCv.wait(lk, [&] { return !inFlight.empty() || !running.load(); });
            if (inFlight.empty()) return;     // shutdown signaled and queue empty
            item = inFlight.front();
            inFlight.pop_front();
        }

        // Wait on this bitstream's completion event. Driver signals it when
        // the encoded packet is ready. 5 s is a sanity-cap; in practice the
        // driver completes within a frame.
        const DWORD waitRes = ::WaitForSingleObject(bsSlots[item.bsIndex].event, 5000);
        if (waitRes != WAIT_OBJECT_0)
        {
            // Treat as a hard drop; return resources without delivering.
            std::lock_guard apiLk(apiMutex);
            if (item.mapped) nvenc.nvEncUnmapInputResource(session, item.mapped);
            std::lock_guard bsLk(bsMutex);
            freeBs.push_back(item.bsIndex);
            bsCv.notify_one();
            continue;
        }

        // Lock the bitstream, copy bytes into a PacketPool slot under the API
        // lock, then drop the lock before invoking the sink (the sink may
        // re-enter the replay buffer's own mutex — overlapping them would
        // serialize the whole pipeline on one critical section).
        EncodedPacket pkt;
        bool          havePkt = false;
        {
            std::unique_lock apiLk(apiMutex);

            NV_ENC_LOCK_BITSTREAM lb{};
            lb.version          = NV_ENC_LOCK_BITSTREAM_VER;
            lb.outputBitstream  = bsSlots[item.bsIndex].output;
            lb.doNotWait        = 1;             // event already signaled

            if (nvenc.nvEncLockBitstream(session, &lb) == NV_ENC_SUCCESS)
            {
                auto slotOpt = packetPool.acquire();
                if (slotOpt && lb.bitstreamSizeInBytes <= slotOpt->capacity)
                {
                    pkt = std::move(*slotOpt);
                    std::memcpy(pkt.data, lb.bitstreamBufferPtr,
                                lb.bitstreamSizeInBytes);
                    pkt.size         = lb.bitstreamSizeInBytes;
                    pkt.ptsUsec      = item.ptsUsec;
                    pkt.dtsUsec      = item.dtsUsec;
                    pkt.durationUsec = item.durationUsec;
                    pkt.isKeyframe   =
                        (lb.pictureType == NV_ENC_PIC_TYPE_IDR) ||
                        (lb.pictureType == NV_ENC_PIC_TYPE_I);
                    havePkt = true;
                }
                nvenc.nvEncUnlockBitstream(session, lb.outputBitstream);
            }

            if (item.mapped)
                nvenc.nvEncUnmapInputResource(session, item.mapped);
        }

        if (havePkt && sink) sink(std::move(pkt));

        // Return the bitstream slot to the free pool.
        {
            std::lock_guard lk(bsMutex);
            freeBs.push_back(item.bsIndex);
        }
        bsCv.notify_one();
    }
}

// ---------------------------------------------------------------------------
// EOS flush — sent during shutdown so any frame still inside NVENC drains.
// ---------------------------------------------------------------------------
void NvencEncoder::Impl::flushEos() noexcept
{
    if (!session) return;

    // Reuse one bitstream slot for the EOS marker.
    std::uint32_t bsIdx = 0;
    {
        std::unique_lock lk(bsMutex);
        if (freeBs.empty()) return;          // every slot in flight — give up
        bsIdx = freeBs.front();
        freeBs.pop_front();
    }

    NV_ENC_PIC_PARAMS p{};
    p.version           = NV_ENC_PIC_PARAMS_VER;
    p.encodePicFlags    = NV_ENC_PIC_FLAG_EOS;
    p.completionEvent   = bsSlots[bsIdx].event;

    std::lock_guard apiLk(apiMutex);
    nvenc.nvEncEncodePicture(session, &p);

    {
        std::lock_guard lk(queueMutex);
        InFlight f{};
        f.bsIndex = bsIdx;
        inFlight.push_back(f);
    }
    queueCv.notify_one();
}

// ===========================================================================
// Public API
// ===========================================================================
NvencEncoder::NvencEncoder(PacketPool& packetPool) noexcept
    : impl_(std::make_unique<Impl>(packetPool))
{}

NvencEncoder::~NvencEncoder() { shutdown(); }

bool NvencEncoder::isAvailableOnThisSystem() noexcept
{
    HMODULE m = ::LoadLibraryW(kNvencDll);
    if (!m) return false;
    auto create = reinterpret_cast<PFN_NvEncodeAPICreateInstance>(
        ::GetProcAddress(m, "NvEncodeAPICreateInstance"));
    bool ok = false;
    if (create)
    {
        NV_ENCODE_API_FUNCTION_LIST fl{};
        fl.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        ok = (create(&fl) == NV_ENC_SUCCESS);
    }
    ::FreeLibrary(m);
    return ok;
}

bool NvencEncoder::isRunning() const noexcept
{
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

Result<void, EncoderError>
NvencEncoder::initialize(ID3D11Device* device, const EncoderConfig& cfg,
                         std::uint32_t width, std::uint32_t height,
                         std::uint32_t fps, PacketSink sink)
{
    if (!device || width == 0 || height == 0 || fps == 0)
        return Result<void, EncoderError>::err(EncoderError::UnsupportedResolution);

    if (isRunning()) shutdown();

    impl_->device = device;
    impl_->cfg    = cfg;
    impl_->width  = width;
    impl_->height = height;
    impl_->fps    = fps;
    impl_->sink   = std::move(sink);
    impl_->frameIndex = 0;
    impl_->forceIdr.store(false);

    if (!impl_->loadDll())
        return Result<void, EncoderError>::err(EncoderError::NvencUnavailable);

    if (auto r = impl_->openSession(); !r.isOk()) { shutdown(); return r; }
    if (auto r = impl_->configureSession(); !r.isOk()) { shutdown(); return r; }

    // 4 bitstreams: one per pool texture plus pipeline depth.
    const std::uint32_t bsCount = std::max<std::uint32_t>(4, cfg.asyncDepth + 2);
    if (auto r = impl_->allocateBitstreams(bsCount); !r.isOk()) { shutdown(); return r; }

    impl_->running.store(true, std::memory_order_release);
    impl_->outputThread = std::thread([this] { impl_->outputLoop(); });

    return Result<void, EncoderError>::ok();
}

Result<void, EncoderError> NvencEncoder::submitFrame(CaptureFrame frame)
{
    if (!isRunning())
        return Result<void, EncoderError>::err(EncoderError::DeviceLost);
    if (!frame.texture)
        return Result<void, EncoderError>::err(EncoderError::InternalFailure);

    // 1. Pick a free bitstream slot — blocks briefly if encoder is back-pressured.
    std::uint32_t bsIdx = 0;
    {
        std::unique_lock lk(impl_->bsMutex);
        impl_->bsCv.wait(lk, [&] {
            return !impl_->freeBs.empty() || !impl_->running.load();
        });
        if (!impl_->running.load())
            return Result<void, EncoderError>::err(EncoderError::DeviceLost);
        bsIdx = impl_->freeBs.front();
        impl_->freeBs.pop_front();
    }

    NV_ENC_REGISTERED_PTR registered = nullptr;
    NV_ENC_INPUT_PTR      mapped     = nullptr;

    {
        std::lock_guard apiLk(impl_->apiMutex);

        registered = impl_->registerInput(frame.texture.Get());
        if (!registered)
        {
            std::lock_guard lk(impl_->bsMutex);
            impl_->freeBs.push_back(bsIdx);
            impl_->bsCv.notify_one();
            return Result<void, EncoderError>::err(EncoderError::InternalFailure);
        }

        NV_ENC_MAP_INPUT_RESOURCE m{};
        m.version            = NV_ENC_MAP_INPUT_RESOURCE_VER;
        m.registeredResource = registered;
        if (impl_->nvenc.nvEncMapInputResource(impl_->session, &m) != NV_ENC_SUCCESS)
        {
            std::lock_guard lk(impl_->bsMutex);
            impl_->freeBs.push_back(bsIdx);
            impl_->bsCv.notify_one();
            return Result<void, EncoderError>::err(EncoderError::InternalFailure);
        }
        mapped = m.mappedResource;

        NV_ENC_PIC_PARAMS p{};
        p.version            = NV_ENC_PIC_PARAMS_VER;
        p.inputWidth         = impl_->width;
        p.inputHeight        = impl_->height;
        p.inputPitch         = impl_->width;
        p.inputBuffer        = mapped;
        p.bufferFmt          = NV_ENC_BUFFER_FORMAT_ARGB;
        p.pictureStruct      = NV_ENC_PIC_STRUCT_FRAME;
        p.outputBitstream    = impl_->bsSlots[bsIdx].output;
        p.completionEvent    = impl_->bsSlots[bsIdx].event;
        p.inputTimeStamp     = static_cast<std::uint64_t>(impl_->frameIndex);
        p.frameIdx           = static_cast<std::uint32_t>(impl_->frameIndex);

        if (impl_->forceIdr.exchange(false))
            p.encodePicFlags |= NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;

        const NVENCSTATUS s = impl_->nvenc.nvEncEncodePicture(impl_->session, &p);
        if (s != NV_ENC_SUCCESS && s != NV_ENC_ERR_NEED_MORE_INPUT)
        {
            impl_->nvenc.nvEncUnmapInputResource(impl_->session, mapped);
            std::lock_guard lk(impl_->bsMutex);
            impl_->freeBs.push_back(bsIdx);
            impl_->bsCv.notify_one();
            return Result<void, EncoderError>::err(EncoderError::InternalFailure);
        }
    }

    // 2. Compute pts/dts/duration from QPC-derived 100-ns ticks → microseconds.
    const std::int64_t ptsUsec = frame.timestamp100ns / 10;
    const std::uint32_t durationUsec = (impl_->fps > 0)
        ? static_cast<std::uint32_t>(1'000'000ull / impl_->fps)
        : 0u;

    // 3. Queue in-flight item for the output thread.
    {
        std::lock_guard lk(impl_->queueMutex);
        Impl::InFlight f{};
        f.bsIndex      = bsIdx;
        f.mapped       = mapped;
        f.registered   = registered;
        f.ptsUsec      = ptsUsec;
        f.dtsUsec      = ptsUsec;            // no B-frames in lowest-latency presets
        f.durationUsec = durationUsec;
        impl_->inFlight.push_back(f);
    }
    impl_->queueCv.notify_one();

    ++impl_->frameIndex;
    return Result<void, EncoderError>::ok();
}

void NvencEncoder::forceKeyframe() noexcept
{
    if (impl_) impl_->forceIdr.store(true, std::memory_order_release);
}

void NvencEncoder::shutdown() noexcept
{
    if (!impl_) return;

    if (impl_->running.exchange(false))
    {
        // Wake any waiter inside submitFrame.
        impl_->bsCv.notify_all();

        // Send EOS so frames already inside NVENC drain through the output thread.
        impl_->flushEos();

        // Let the output thread observe shutdown and finish remaining work.
        impl_->queueCv.notify_all();
        if (impl_->outputThread.joinable())
            impl_->outputThread.join();
    }

    // Free NVENC resources. Order matters: unregister inputs, then bitstreams,
    // then destroy encoder, then unload DLL.
    {
        std::lock_guard apiLk(impl_->apiMutex);
        impl_->unregisterAllInputs();
        impl_->destroyBitstreams();
        if (impl_->session && impl_->nvenc.nvEncDestroyEncoder)
        {
            impl_->nvenc.nvEncDestroyEncoder(impl_->session);
            impl_->session = nullptr;
        }
    }
    impl_->unloadDll();
    impl_->sink = nullptr;
}

} // namespace steiger
