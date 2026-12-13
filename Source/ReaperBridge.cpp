#include "ReaperBridge.h"
#include <pluginterfaces/base/funknown.h>

namespace
{
    // Layout from REAPER SDK's reaper_vst3_interfaces.h (REAPER 5.02+)
    class IReaperHostApplication : public Steinberg::FUnknown
    {
    public:
        virtual void* PLUGIN_API getReaperApi (Steinberg::CStringA funcname) = 0;
        virtual void* PLUGIN_API getReaperParent (Steinberg::uint32 w) = 0; // 1 track, 2 take, 3 project
        virtual void* PLUGIN_API reaperExtended (Steinberg::uint32 call, void* p1, void* p2, void* p3) = 0;
    };

    const Steinberg::TUID reaperHostIID = INLINE_UID (0x79655E36, 0x77EE4267, 0xA573FEF7, 0x4912C27C);

    IReaperHostApplication* asReaper (void* p) { return static_cast<IReaperHostApplication*> (p); }

    using CreateAccFn  = void* (*) (void* track);
    using DestroyAccFn = void (*) (void* acc);
    using AccTimeFn    = double (*) (void* acc);
    using AccSamplesFn = int (*) (void* acc, int samplerate, int numchannels, double starttime, int numsamples, double* buf);

    using CountItemsFn = int (*) (void* track);
    using GetItemFn    = void* (*) (void* track, int idx);
    using PtrFn        = void* (*) (void*);
    using BoolFn       = bool (*) (void*);
    using InfoFn       = double (*) (void* obj, const char* name);
    using CountEvtsFn  = int (*) (void* take, int* notes, int* ccs, int* sysex);
    using GetNoteFn    = bool (*) (void* take, int idx, bool* sel, bool* muted, double* startppq, double* endppq, int* chan, int* pitch, int* vel);
    using PpqToTimeFn  = double (*) (void* take, double ppq);
    using SrcLenFn     = double (*) (void* src, bool* isQN);
    using QnToPpqFn    = double (*) (void* take, double qn);
}

ReaperBridge::~ReaperBridge()
{
    end();
    if (host != nullptr)
        asReaper (host)->release();
}

void ReaperBridge::setHostContext (Steinberg::FUnknown* hostContext)
{
    if (hostContext == nullptr || host != nullptr)
        return;
    void* obj = nullptr;
    if (hostContext->queryInterface (reaperHostIID, &obj) == Steinberg::kResultOk && obj != nullptr)
        host = obj;   // keep the reference; released in destructor
}

bool ReaperBridge::begin (double sampleRate, juce::String& error)
{
    end();
    if (host == nullptr) { error = "not in REAPER"; return false; }
    auto* h = asReaper (host);
    auto create = reinterpret_cast<CreateAccFn> (h->getReaperApi ("CreateTrackAudioAccessor"));
    auto tStart = reinterpret_cast<AccTimeFn>   (h->getReaperApi ("GetAudioAccessorStartTime"));
    auto tEnd   = reinterpret_cast<AccTimeFn>   (h->getReaperApi ("GetAudioAccessorEndTime"));
    if (create == nullptr || tStart == nullptr || tEnd == nullptr) { error = "this REAPER version can't share track audio"; return false; }

    void* track = h->getReaperParent (1);
    if (track == nullptr) { error = "not on a track"; return false; }

    // MIDI-only tracks: the synth makes the sound live, there is no audio to read
    auto countItems = reinterpret_cast<CountItemsFn> (h->getReaperApi ("CountTrackMediaItems"));
    auto getItem    = reinterpret_cast<GetItemFn>    (h->getReaperApi ("GetTrackMediaItem"));
    auto activeTake = reinterpret_cast<PtrFn>        (h->getReaperApi ("GetActiveTake"));
    auto isMidi     = reinterpret_cast<BoolFn>       (h->getReaperApi ("TakeIsMIDI"));
    if (countItems != nullptr && getItem != nullptr && activeTake != nullptr && isMidi != nullptr)
    {
        int audioItems = 0, midiItems = 0;
        const int n = countItems (track);
        for (int i = 0; i < n; ++i)
            if (void* take = activeTake (getItem (track, i)))
                (isMidi (take) ? midiItems : audioItems)++;
        if (audioItems == 0) { error = midiItems > 0 ? "MIDI track: the synth only makes sound while playing" : "no audio items on this track"; return false; }
    }

    accessor = create (track);
    if (accessor == nullptr) { error = "REAPER couldn't read this track"; return false; }
    rate = sampleRate > 0 ? sampleRate : 48000.0;
    t0 = tStart (accessor);
    t1 = tEnd (accessor);
    pos = t0;
    if (! (t1 - t0 > 5.0)) { end(); error = "no audio items on this track"; return false; }
    return true;
}

bool ReaperBridge::read (std::vector<float>& left, std::vector<float>& right, double secondsPerCall)
{
    if (host == nullptr || accessor == nullptr) return false;
    auto samples = reinterpret_cast<AccSamplesFn> (asReaper (host)->getReaperApi ("GetAudioAccessorSamples"));
    if (samples == nullptr) return false;

    const double until = std::min (t1, pos + secondsPerCall);
    const int chunk = 8192;
    buf.resize ((size_t) chunk * 2);
    while (pos < until)
    {
        const int want = (int) std::min ((double) chunk, std::ceil ((until - pos) * rate));
        if (want <= 0) break;
        const int ok = samples (accessor, (int) rate, 2, pos, want, buf.data());
        for (int i = 0; i < want; ++i)
        {
            left.push_back  (ok > 0 ? (float) buf[(size_t) i * 2]     : 0.0f);
            right.push_back (ok > 0 ? (float) buf[(size_t) i * 2 + 1] : 0.0f);
        }
        pos += want / rate;
    }
    return pos < t1 - 1.0e-6;
}

float ReaperBridge::progress() const
{
    return t1 > t0 ? (float) juce::jlimit (0.0, 1.0, (pos - t0) / (t1 - t0)) : 0.0f;
}

void ReaperBridge::end()
{
    if (accessor != nullptr && host != nullptr)
        if (auto destroy = reinterpret_cast<DestroyAccFn> (asReaper (host)->getReaperApi ("DestroyAudioAccessor")))
            destroy (accessor);
    accessor = nullptr;
}

bool ReaperBridge::readNotes (std::vector<Note>& out, int maxNotes) const
{
    out.clear();
    if (host == nullptr) return false;
    auto* h = asReaper (host);
    auto countItems = reinterpret_cast<CountItemsFn> (h->getReaperApi ("CountTrackMediaItems"));
    auto getItem    = reinterpret_cast<GetItemFn>    (h->getReaperApi ("GetTrackMediaItem"));
    auto activeTake = reinterpret_cast<PtrFn>        (h->getReaperApi ("GetActiveTake"));
    auto isMidi     = reinterpret_cast<BoolFn>       (h->getReaperApi ("TakeIsMIDI"));
    auto itemInfo   = reinterpret_cast<InfoFn>       (h->getReaperApi ("GetMediaItemInfo_Value"));
    auto countEvts  = reinterpret_cast<CountEvtsFn>  (h->getReaperApi ("MIDI_CountEvts"));
    auto getNote    = reinterpret_cast<GetNoteFn>    (h->getReaperApi ("MIDI_GetNote"));
    auto ppqToTime  = reinterpret_cast<PpqToTimeFn>  (h->getReaperApi ("MIDI_GetProjTimeFromPPQPos"));
    if (countItems == nullptr || getItem == nullptr || activeTake == nullptr || isMidi == nullptr || itemInfo == nullptr
        || countEvts == nullptr || getNote == nullptr || ppqToTime == nullptr)
        return false;

    void* track = h->getReaperParent (1);
    if (track == nullptr) return false;

    const int ni = countItems (track);
    for (int i = 0; i < ni && (int) out.size() < maxNotes; ++i)
    {
        void* item = getItem (track, i);
        if (item == nullptr || itemInfo (item, "B_MUTE") > 0.5) continue;
        void* take = activeTake (item);
        if (take == nullptr || ! isMidi (take)) continue;
        const double iStart = itemInfo (item, "D_POSITION"), iEnd = iStart + itemInfo (item, "D_LENGTH");

        // looped items repeat their notes: work out one loop's length in PPQ
        double loopPpq = 0;
        if (itemInfo (item, "B_LOOPSRC") > 0.5)
        {
            auto takeSrc = reinterpret_cast<PtrFn>    (h->getReaperApi ("GetMediaItemTake_Source"));
            auto srcLen  = reinterpret_cast<SrcLenFn> (h->getReaperApi ("GetMediaSourceLength"));
            auto qnToPpq = reinterpret_cast<QnToPpqFn> (h->getReaperApi ("MIDI_GetPPQPosFromProjQN"));
            if (takeSrc != nullptr && srcLen != nullptr && qnToPpq != nullptr)
                if (void* src = takeSrc (take))
                {
                    bool isQN = false;
                    const double len = srcLen (src, &isQN);
                    if (isQN && len > 0.01) loopPpq = qnToPpq (take, 1000.0 + len) - qnToPpq (take, 1000.0);
                }
        }

        int notes = 0, ccs = 0, sx = 0;
        countEvts (take, &notes, &ccs, &sx);
        for (int rep = -1; rep < 1000 && (int) out.size() < maxNotes; ++rep)
        {
            if (rep != 0 && loopPpq <= 0) continue;
            const double shift = rep * loopPpq;
            bool any = false, past = true;
            for (int k = 0; k < notes && (int) out.size() < maxNotes; ++k)
            {
                bool sel = false, muted = false; double sp = 0, ep = 0; int chan = 0, pitch = 0, vel = 0;
                if (! getNote (take, k, &sel, &muted, &sp, &ep, &chan, &pitch, &vel) || muted) continue;
                if (loopPpq > 0 && sp >= loopPpq) continue;   // beyond the loop: never heard
                const double ns = ppqToTime (take, sp + shift), ne = ppqToTime (take, std::min (ep, loopPpq > 0 ? loopPpq : ep) + shift);
                if (ns < iEnd) past = false;
                const double s = std::max (iStart, ns), e = std::min (iEnd, ne);
                if (e > s) { out.push_back ({ s, e, pitch }); any = true; }
            }
            if (rep > 0 && (past || ! any)) break;
        }
    }
    std::sort (out.begin(), out.end(), [] (const Note& a, const Note& b) { return a.start < b.start; });
    return true;
}
