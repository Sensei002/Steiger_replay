// ---------------------------------------------------------------------------
// Mp4Muxer.cpp
//
// FFmpeg-isms in one place
// ------------------------
// * Output context is allocated with format "mp4". The `mov` muxer is what
//   actually does the work; it also produces .mp4.
// * `movflags=+faststart` triggers a second pass at write_trailer that moves
//   the moov atom to the front of the file. Cost is one extra full-file read
//   and rewrite; benefit is instant scrubbing in every player.
// * NVENC outputs Annex-B (start-code prefixed) NAL units. The MP4 muxer for
//   H.264/HEVC handles Annex-B input natively (it converts to length-prefixed
//   `mdat` slices internally) as long as codecpar->extradata is set.
// * The `extract_extradata` bitstream filter scans the first IDR for SPS/PPS
//   (or VPS/SPS/PPS for HEVC) and emits them via packet side-data. We copy
//   them into codecpar->extradata before write_header — without this, the
//   muxer would refuse to start or produce a file without a valid avcC/hvcC.
//
// Snapshot/lock note
// ------------------
// `IReplayBuffer::snapshotLast()` holds the buffer mutex for the duration of
// its visitor callback. We mux directly inside the visitor: each packet is
// copied into an AVPacket and handed to the muxer in-line. The buffer push()
// path is therefore blocked for the duration of the file write (~200 ms on
// SSD for a 60 s clip; documented in BUILD.md as the NVMe recommendation).
// The alternative — copying ~100 MB of bitstream into RAM first — would push
// us past the 300 MB working-set budget for the larger presets.
// ---------------------------------------------------------------------------

#include "Mp4Muxer.h"

#include "../core/ThreadName.h"
#include "../platform/WindowsUtils.h"

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <libavutil/opt.h>
}

#include <cstring>
#include <system_error>

namespace steiger
{

namespace
{

constexpr std::size_t kQueueLimit  = 4;
constexpr AVRational  kTimebase    = {1, 1000000}; // microseconds

[[nodiscard]] AVCodecID toAvCodecId(EncoderCodec c) noexcept
{
    return (c == EncoderCodec::HEVC) ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264;
}

// Convert a wide path (UTF-16) to UTF-8 — libavformat takes char*.
[[nodiscard]] std::string pathToUtf8(const std::filesystem::path& p)
{
    return win::toUtf8(p.wstring());
}

[[nodiscard]] std::wstring sanitizeFileStem(std::wstring s)
{
    static constexpr wchar_t kBad[] = L"<>:\"/\\|?*";
    for (auto& ch : s)
        for (wchar_t b : kBad)
            if (ch == b) { ch = L'_'; break; }
    if (s.empty()) s = L"clip";
    return s;
}

[[nodiscard]] std::wstring timestampStamp()
{
    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    wchar_t buf[32];
    ::swprintf_s(buf, L"%04u%02u%02u-%02u%02u%02u",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

} // namespace

// ===========================================================================
// PImpl
// ===========================================================================
struct Mp4Muxer::Impl
{
    explicit Impl(StreamConfig c) : cfg(std::move(c)) {}

    StreamConfig                     cfg;
    std::thread                      worker;
    std::atomic<bool>                stop{false};
    std::atomic<bool>                busy{false};

    struct Job
    {
        std::chrono::seconds   span{};
        IReplayBuffer*         source = nullptr;
        std::filesystem::path  outDir;
        std::wstring           suggestedName;
        CompletionHandler      done;
    };

    std::mutex                       qMutex;
    std::condition_variable          qCv;
    std::deque<Job>                  queue;

    // ---- run loop ----
    void run() noexcept;
    Result<ClipMetadata, ClipWriterError> writeOne(Job& job) noexcept;
};

// ===========================================================================
// Mux session — holds the AVFormatContext + extradata + counters for one clip
// ===========================================================================
namespace
{

struct MuxSession
{
    AVFormatContext* fmt        = nullptr;
    AVStream*        stream     = nullptr;
    AVBSFContext*    bsf        = nullptr;       // extract_extradata
    bool             headerDone = false;
    bool             ok         = true;

    std::int64_t     firstPtsUs = AV_NOPTS_VALUE; // baseline for normalization
    std::int64_t     lastDtsUs  = AV_NOPTS_VALUE; // monotonicity guard
    std::uint64_t    frames     = 0;
    std::uint64_t    bytes      = 0;
    std::int64_t     spanUs     = 0;

    ~MuxSession()
    {
        if (bsf) { av_bsf_free(&bsf); }
        if (fmt)
        {
            if (fmt->pb && !(fmt->oformat->flags & AVFMT_NOFILE))
                avio_closep(&fmt->pb);
            avformat_free_context(fmt);
            fmt = nullptr;
        }
    }
};

[[nodiscard]] bool initBsf(MuxSession& s, AVCodecID codec) noexcept
{
    const AVBitStreamFilter* filt = av_bsf_get_by_name("extract_extradata");
    if (!filt) return false;
    if (av_bsf_alloc(filt, &s.bsf) < 0) return false;
    s.bsf->par_in->codec_id = codec;
    return av_bsf_init(s.bsf) >= 0;
}

// Pulls SPS/PPS/(VPS) out of the first IDR via the extract_extradata BSF and
// copies them into stream codecpar so write_header can build avcC/hvcC.
[[nodiscard]] bool seedExtradata(MuxSession& s, const std::uint8_t* data,
                                  std::uint32_t size) noexcept
{
    AVPacket* in = av_packet_alloc();
    if (!in) return false;
    if (av_new_packet(in, static_cast<int>(size)) < 0)
    {
        av_packet_free(&in);
        return false;
    }
    std::memcpy(in->data, data, size);
    in->flags |= AV_PKT_FLAG_KEY;

    if (av_bsf_send_packet(s.bsf, in) < 0)
    {
        av_packet_free(&in);
        return false;
    }
    av_packet_free(&in);

    AVPacket* out = av_packet_alloc();
    if (!out) return false;

    bool gotExtradata = false;
    while (av_bsf_receive_packet(s.bsf, out) == 0)
    {
        std::size_t sdSize = 0;
        const std::uint8_t* sd =
            av_packet_get_side_data(out, AV_PKT_DATA_NEW_EXTRADATA, &sdSize);
        if (sd && sdSize > 0)
        {
            auto* buf = static_cast<std::uint8_t*>(
                av_mallocz(sdSize + AV_INPUT_BUFFER_PADDING_SIZE));
            if (buf)
            {
                std::memcpy(buf, sd, sdSize);
                if (s.stream->codecpar->extradata)
                    av_freep(&s.stream->codecpar->extradata);
                s.stream->codecpar->extradata      = buf;
                s.stream->codecpar->extradata_size = static_cast<int>(sdSize);
                gotExtradata = true;
            }
        }
        av_packet_unref(out);
    }
    av_packet_free(&out);
    return gotExtradata;
}

[[nodiscard]] bool writeOnePacket(MuxSession& s, const EncodedPacket& pkt) noexcept
{
    AVPacket* p = av_packet_alloc();
    if (!p) return false;
    if (av_new_packet(p, static_cast<int>(pkt.size)) < 0)
    {
        av_packet_free(&p);
        return false;
    }
    std::memcpy(p->data, pkt.data, pkt.size);
    p->stream_index = s.stream->index;

    if (s.firstPtsUs == AV_NOPTS_VALUE) s.firstPtsUs = pkt.ptsUsec;
    const std::int64_t pts = pkt.ptsUsec - s.firstPtsUs;
    std::int64_t       dts = pkt.dtsUsec - s.firstPtsUs;

    // Muxer requires monotonic DTS. NVENC w/o B-frames gives dts == pts, but
    // re-orderings under VBR can slip — clamp to last+1us.
    if (s.lastDtsUs != AV_NOPTS_VALUE && dts <= s.lastDtsUs)
        dts = s.lastDtsUs + 1;
    s.lastDtsUs = dts;

    p->pts      = pts;
    p->dts      = dts;
    p->duration = static_cast<std::int64_t>(pkt.durationUsec);
    if (pkt.isKeyframe) p->flags |= AV_PKT_FLAG_KEY;

    const int r = av_interleaved_write_frame(s.fmt, p);
    av_packet_free(&p);
    if (r < 0) return false;

    ++s.frames;
    s.bytes += pkt.size;
    s.spanUs = pts; // last seen pts = clip duration in stream timebase
    return true;
}

} // namespace

// ===========================================================================
// Worker loop
// ===========================================================================
void Mp4Muxer::Impl::run() noexcept
{
    win::setCurrentThreadName(L"steiger.clip-writer");

    while (true)
    {
        Job job;
        {
            std::unique_lock lk(qMutex);
            qCv.wait(lk, [&] { return stop.load() || !queue.empty(); });
            if (stop.load() && queue.empty()) return;
            job = std::move(queue.front());
            queue.pop_front();
        }

        busy.store(true, std::memory_order_release);
        auto res = writeOne(job);
        busy.store(false, std::memory_order_release);

        if (job.done) job.done(std::move(res));
    }
}

// ===========================================================================
// One clip
// ===========================================================================
Result<ClipMetadata, ClipWriterError>
Mp4Muxer::Impl::writeOne(Job& job) noexcept
{
    using R = Result<ClipMetadata, ClipWriterError>;

    if (!job.source)
        return R::err(ClipWriterError::InsufficientHistory);

    // ---- output path: <outDir>/<sanitized>__<timestamp>.mp4 -------------
    std::error_code ec;
    std::filesystem::create_directories(job.outDir, ec);
    if (ec) return R::err(ClipWriterError::DirectoryNotWritable);

    const std::wstring stem      = sanitizeFileStem(job.suggestedName);
    const std::wstring stamp     = timestampStamp();
    const std::wstring finalName = stem + L"__" + stamp + L".mp4";
    const std::wstring partName  = finalName + L".part";

    const std::filesystem::path finalPath = job.outDir / finalName;
    const std::filesystem::path partPath  = job.outDir / partName;

    // ---- libavformat setup ----------------------------------------------
    MuxSession s;
    const std::string partUtf8 = pathToUtf8(partPath);

    if (avformat_alloc_output_context2(&s.fmt, nullptr, "mp4",
                                        partUtf8.c_str()) < 0 || !s.fmt)
        return R::err(ClipWriterError::MuxerInitFailed);

    s.stream = avformat_new_stream(s.fmt, nullptr);
    if (!s.stream) return R::err(ClipWriterError::MuxerInitFailed);

    const AVCodecID codec = toAvCodecId(cfg.codec);

    s.stream->time_base                = kTimebase;
    s.stream->avg_frame_rate           = AVRational{ static_cast<int>(cfg.fps), 1 };
    s.stream->r_frame_rate             = AVRational{ static_cast<int>(cfg.fps), 1 };
    s.stream->codecpar->codec_type     = AVMEDIA_TYPE_VIDEO;
    s.stream->codecpar->codec_id       = codec;
    s.stream->codecpar->width          = static_cast<int>(cfg.width);
    s.stream->codecpar->height         = static_cast<int>(cfg.height);
    s.stream->codecpar->format         = AV_PIX_FMT_YUV420P;
    s.stream->codecpar->bit_rate       = static_cast<std::int64_t>(cfg.bitrateKbps) * 1000;
    s.stream->codecpar->profile        = AV_PROFILE_UNKNOWN;

    if (!initBsf(s, codec))
        return R::err(ClipWriterError::MuxerInitFailed);

    // ---- snapshot from buffer -------------------------------------------
    // We need extradata from the FIRST packet before opening the file, so the
    // walk does: (1) extract extradata from the first packet, (2) on the next
    // packet open the IO + write_header, then write packet 1 (kept aside) and
    // every subsequent one.
    bool firstSeen   = false;
    bool ioOpen      = false;
    EncodedPacket firstSavedView{}; // shallow copy retained for write after header

    auto visit = [&](const EncodedPacket& pkt) -> bool
    {
        if (!s.ok) return false;

        if (!firstSeen)
        {
            firstSeen = true;
            if (!seedExtradata(s, pkt.data, pkt.size))
            {
                s.ok = false;
                return false;
            }
            // Keep a view of the first packet's metadata; we still need to
            // mux it after open_io + write_header.
            firstSavedView.data         = pkt.data;
            firstSavedView.size         = pkt.size;
            firstSavedView.capacity     = 0;        // view-only
            firstSavedView.ptsUsec      = pkt.ptsUsec;
            firstSavedView.dtsUsec      = pkt.dtsUsec;
            firstSavedView.durationUsec = pkt.durationUsec;
            firstSavedView.isKeyframe   = pkt.isKeyframe;
            firstSavedView.pool         = nullptr;
            return true; // visit next
        }

        if (!ioOpen)
        {
            if (avio_open(&s.fmt->pb, partUtf8.c_str(), AVIO_FLAG_WRITE) < 0)
            { s.ok = false; return false; }

            AVDictionary* opts = nullptr;
            av_dict_set(&opts, "movflags", "+faststart", 0);
            const int r = avformat_write_header(s.fmt, &opts);
            av_dict_free(&opts);
            if (r < 0) { s.ok = false; return false; }
            s.headerDone = true;
            ioOpen       = true;

            if (!writeOnePacket(s, firstSavedView)) { s.ok = false; return false; }
        }

        if (!writeOnePacket(s, pkt)) { s.ok = false; return false; }
        return true;
    };

    // The buffer guarantees the first packet emitted is an IDR.
    auto snap = job.source->snapshotLast(job.span, visit);
    if (!snap.isOk())
    {
        // visit may not have run at all — nothing to clean beyond MuxSession dtor.
        std::filesystem::remove(partPath, ec);
        return R::err(ClipWriterError::InsufficientHistory);
    }
    if (!s.ok || !s.headerDone)
    {
        std::filesystem::remove(partPath, ec);
        return R::err(ClipWriterError::WriteFailed);
    }

    if (av_write_trailer(s.fmt) < 0)
    {
        std::filesystem::remove(partPath, ec);
        return R::err(ClipWriterError::WriteFailed);
    }

    // Drop AVIO so the rename below isn't fighting the OS for the handle.
    if (s.fmt->pb && !(s.fmt->oformat->flags & AVFMT_NOFILE))
        avio_closep(&s.fmt->pb);

    // ---- atomic rename ---------------------------------------------------
    std::filesystem::rename(partPath, finalPath, ec);
    if (ec)
    {
        // Some filesystems refuse rename across boundaries — fall back to copy.
        std::filesystem::copy_file(partPath, finalPath,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) return R::err(ClipWriterError::WriteFailed);
        std::filesystem::remove(partPath, ec);
    }

    // ---- metadata --------------------------------------------------------
    ClipMetadata m{};
    m.path        = finalPath;
    m.displayName = stem;
    m.savedAt     = std::chrono::system_clock::now();
    m.duration    = std::chrono::milliseconds(s.spanUs / 1000);
    m.width       = cfg.width;
    m.height      = cfg.height;
    m.frameRate   = cfg.fps;
    m.bitrateKbps = cfg.bitrateKbps;
    m.sizeBytes   = static_cast<std::uint64_t>(
        std::filesystem::file_size(finalPath, ec));
    if (ec) m.sizeBytes = s.bytes; // best-effort fallback

    return R::ok(std::move(m));
}

// ===========================================================================
// Public API
// ===========================================================================
Mp4Muxer::Mp4Muxer(StreamConfig cfg)
    : impl_(std::make_unique<Impl>(std::move(cfg)))
{
    impl_->worker = std::thread([this] { impl_->run(); });
}

Mp4Muxer::~Mp4Muxer()
{
    if (!impl_) return;
    impl_->stop.store(true, std::memory_order_release);
    impl_->qCv.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
}

bool Mp4Muxer::isBusy() const noexcept
{
    if (!impl_) return false;
    if (impl_->busy.load(std::memory_order_acquire)) return true;
    std::lock_guard lk(impl_->qMutex);
    return !impl_->queue.empty();
}

void Mp4Muxer::saveLast(std::chrono::seconds      span,
                        IReplayBuffer&            source,
                        std::filesystem::path     outDirectory,
                        std::wstring              suggestedName,
                        CompletionHandler         done)
{
    Impl::Job job;
    job.span          = span;
    job.source        = &source;
    job.outDir        = std::move(outDirectory);
    job.suggestedName = std::move(suggestedName);
    job.done          = std::move(done);

    {
        std::lock_guard lk(impl_->qMutex);
        if (impl_->queue.size() >= kQueueLimit)
        {
            // Reject rather than block — saveLast is called from the hotkey
            // thread; queue overflow means we'd stall the UI.
            if (job.done) job.done(Result<ClipMetadata, ClipWriterError>::err(
                                       ClipWriterError::Cancelled));
            return;
        }
        impl_->queue.push_back(std::move(job));
    }
    impl_->qCv.notify_one();
}

} // namespace steiger
