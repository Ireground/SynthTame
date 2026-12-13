#pragma once
// SynthTame - the correction engines. No JUCE dependency, so they can be tested offline.
//
// Engine: the learned bands (clean dynamic EQ, like AutoTame).
// Follow: a bank of narrow dynamic cuts that chase resonances as they move (filter sweeps,
//         whistling chords, fizzy supersaws), a little like Soothe.
//
// Why it stays clean:
//  * Filter coefficients never move while a band works. The cut is made by mixing a fixed
//    band-pass back into the signal with a time-varying gain (y = x + (G - 1) * bandpass),
//    a textbook peaking EQ whose only moving part is one multiplier.
//  * Gains are interpolated sample by sample.
//  * Detection is level-independent (band energy relative to its surroundings).
//  * No saturation anywhere: nothing to alias, so no oversampling is needed.

#include "Analyzer.h"

namespace st
{
//==============================================================================
// Topology-preserving state variable filter (Andrew Simper).
struct SVF
{
    double ic1 = 0, ic2 = 0, a1 = 1, a2 = 0, a3 = 0, k = 1;

    void reset() { ic1 = ic2 = 0; }
    void set (double sr, double fc, double q)
    {
        fc = std::clamp (fc, 10.0, sr * 0.45);
        const double g = std::tan (kPi * fc / sr);
        k = 1.0 / q;
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    inline void tick (double x, double& lp, double& bp, double& hp)
    {
        const double v3 = x - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
    inline double bandNorm (double x) { double l, b, h; tick (x, l, b, h); return k * b; }   // 0 dB at centre
    inline double high (double x)     { double l, b, h; tick (x, l, b, h); return h; }
};

//==============================================================================
struct Settings
{
    float amount = 1.0f;       // 0..1.5
    float speed = 1.0f;        // time multiplier: 2 = smooth, 1 = normal, 0.5 = fast
    bool  learning = false;
    int   listenBand = -1;     // hear only what one band removes
};

struct BandInfo
{
    bool  active = false, enabled = true;
    BandSpec spec;
    float cutDb = 0.0f;
    float threshold = 0.0f;
    long  learnTicks = 0;
};

//==============================================================================
class Engine
{
public:
    static constexpr int kMaxBands = 10;
    static constexpr int kTick = 16;
    static constexpr double kLookaheadMs = 5.0;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        look = std::max (1, (int) std::lround (kLookaheadMs * 0.001 * sr));
        for (auto& d : delay) d.assign ((size_t) look, 0.0f);
        dpos = 0;
        bbHp.set (sr, 150.0, 0.7071);
        bbHp.reset();
        for (auto& s : slots) configure (s, false);
        tick = 0; bbFast = bbSlow = 0; peakHold = -120;
    }

    int latency() const { return look; }
    void setSettings (const Settings& s) { set = s; }
    void setNotes (const NoteMask& m) { notes = m; }

    // A new analysis arrived: keep bands that are still there, fade out the ones that went away,
    // start new ones. Locked bands (learned earlier) never fade out here.
    void applyAnalysis (const AnalysisResult& r)
    {
        bool used[kMaxBands] {};
        for (int i = 0; i < r.numBands; ++i)
        {
            const auto& sp = r.bands[(size_t) i];
            int best = -1; double bestD = sp.kind == BandSpec::fizz || sp.kind == BandSpec::harsh || sp.kind == BandSpec::mud ? 1.5 : 1.0 / 6.0;
            for (int j = 0; j < kMaxBands; ++j)
            {
                auto& s = slots[(size_t) j];
                if (! s.active || used[j] || s.spec.type != sp.type) continue;
                if ((s.spec.kind == BandSpec::noteRing) != (sp.kind == BandSpec::noteRing)) continue;
                if (isBroad (sp) != isBroad (s.spec) || (isBroad (sp) && s.spec.kind != sp.kind)) continue;
                const double d = std::abs (std::log2 (sp.freq / s.target.freq));
                if (d < bestD) { bestD = d; best = j; }
            }
            if (best >= 0)
            {
                auto& s = slots[(size_t) best];
                used[best] = true;
                if (s.locked && sp.residual < s.spec.residual) continue;
                s.target = sp;
                s.spec.kind = sp.kind; s.spec.maxCut = sp.maxCut; s.spec.residual = sp.residual;
                s.spec.note1 = sp.note1; s.spec.note2 = sp.note2; s.spec.harmonic = sp.harmonic;
                s.retiring = false; s.pending = false;
            }
            else
            {
                int free = -1;
                for (int j = 0; j < kMaxBands && free < 0; ++j) if (! slots[(size_t) j].active && ! used[j]) free = j;
                if (free < 0)
                    for (int j = 0; j < kMaxBands && free < 0; ++j)
                        if (! used[j] && ! slots[(size_t) j].locked && ! isInResult (r, slots[(size_t) j])) free = j;
                if (free < 0)
                {
                    double weakest = sp.residual - 1.0;
                    for (int j = 0; j < kMaxBands; ++j)
                    {
                        const auto& s = slots[(size_t) j];
                        if (used[j] || ! s.locked || isBroad (s.spec) != isBroad (sp)) continue;
                        if (s.spec.residual < weakest) { weakest = s.spec.residual; free = j; }
                    }
                }
                if (free < 0) continue;
                used[free] = true;
                auto& s = slots[(size_t) free];
                if (s.active) { s.retiring = true; s.pending = true; s.next = sp; s.locked = false; }
                else          { s.spec = sp; s.target = sp; s.enabled = true; s.locked = false; configure (s, true); s.active = true; }
            }
        }
        for (int j = 0; j < kMaxBands; ++j)
            if (! used[j] && slots[(size_t) j].active && ! slots[(size_t) j].locked) slots[(size_t) j].retiring = true;
    }

    void lockAll()   { for (auto& s : slots) if (s.active && ! s.retiring) s.locked = true; }
    void unlockAll() { for (auto& s : slots) s.locked = false; }
    void removeBand (int i)
    {
        if (i < 0 || i >= kMaxBands) return;
        auto& s = slots[(size_t) i];
        if (s.active) { s.locked = false; s.pending = false; s.retiring = true; }
    }
    void clearBands()
    {
        for (auto& s : slots) { s.active = s.pending = s.retiring = s.locked = false; s.cut = 0; s.gPrev = s.gNow = 1; }
    }
    void restoreBand (int i, const BandInfo& b)
    {
        auto& s = slots[(size_t) i];
        s.spec = s.target = b.spec;
        s.enabled = b.enabled;
        s.locked = s.retiring = s.pending = false;
        configure (s, true);
        s.thr = b.threshold;
        s.n = b.learnTicks;
        s.active = b.active;
    }
    void setBandEnabled (int i, bool on) { slots[(size_t) i].enabled = on; }

    BandInfo info (int i) const
    {
        const auto& s = slots[(size_t) i];
        BandInfo b;
        b.active = s.active && ! (s.retiring && s.cut < 0.05);
        b.enabled = s.enabled;
        b.spec = s.spec;
        b.cutDb = (float) s.cut;
        b.threshold = (float) s.thr;
        b.learnTicks = s.n;
        return b;
    }

    //==========================================================================
    // ch: 1 or 2 channels. Detection runs on their sum (stereo-linked).
    void process (float* const* ch, int numCh, int n)
    {
        numCh = std::min (numCh, 2);
        for (int i = 0; i < n; ++i)
        {
            double in[2] = { ch[0][i], numCh > 1 ? ch[1][i] : ch[0][i] };
            const double mono = numCh > 1 ? 0.5 * (in[0] + in[1]) : in[0];
            const double bb = bbHp.high (mono);
            bbFast += 0.002 * (bb * bb - bbFast);

            for (auto& s : slots)
            {
                if (! s.active) continue;
                const double nx = s.spec.type == BandSpec::highShelf ? s.detHp.high (mono) : s.det.bandNorm (mono);
                s.pn += s.aDet * (nx * nx - s.pn);
                const double rx = isBroad (s.spec) ? bb : s.ref.bandNorm (mono);
                s.pr += s.aDet * (rx * rx - s.pr);
            }

            if (++tick >= kTick) { tick = 0; control(); }
            const double frac = (double) (tick + 1) / kTick;

            for (int c = 0; c < numCh; ++c)
            {
                auto& d = delay[(size_t) c];
                const double x = d[(size_t) dpos];
                d[(size_t) dpos] = (float) in[c];
                double y = x, listen = 0;
                for (int k = 0; k < kMaxBands; ++k)
                {
                    auto& s = slots[(size_t) k];
                    if (! s.active) continue;
                    const double g = s.gPrev + (s.gNow - s.gPrev) * frac;
                    double out;
                    if (s.spec.type == BandSpec::highShelf)
                    {
                        double lp, bp, hp;
                        auto& f = s.eq[(size_t) c];
                        f.tick (y, lp, bp, hp);
                        out = lp + std::sqrt (g) * f.k * bp + g * hp;
                    }
                    else
                        out = y + (g - 1.0) * s.eq[(size_t) c].bandNorm (y);
                    if (k == set.listenBand) listen = out - y;
                    y = out;
                }
                ch[c][i] = (float) (set.listenBand >= 0 ? listen : y);
            }
            dpos = (dpos + 1) % look;
        }
    }

    static bool isBroad (const BandSpec& b) { return b.kind == BandSpec::harsh || b.kind == BandSpec::fizz || b.kind == BandSpec::mud; }

private:
    struct Slot
    {
        bool active = false, retiring = false, pending = false, enabled = true, locked = false;
        BandSpec spec, target, next;
        SVF det, ref, detHp;
        std::array<SVF, 2> eq;
        double pn = 0, pr = 0, aDet = 0.01;
        double thr = 0; long n = 0;
        double gate = 0, cut = 0, gPrev = 1, gNow = 1;
    };

    static bool isInResult (const AnalysisResult& r, const Slot& s)
    {
        for (int i = 0; i < r.numBands; ++i)
            if (r.bands[(size_t) i].type == s.spec.type && std::abs (std::log2 (r.bands[(size_t) i].freq / s.target.freq)) < 1.0 / 6.0)
                return true;
        return false;
    }

    void configure (Slot& s, bool resetLearning)
    {
        const double f = s.spec.freq;
        if (s.spec.type == BandSpec::highShelf)
        {
            s.detHp.set (sr, f, 0.7071);
            for (auto& e : s.eq) e.set (sr, f, 0.7071);
        }
        else
        {
            const double qd = isBroad (s.spec) ? std::max (1.0, (double) s.spec.q) : std::max (3.0, (double) s.spec.q);
            s.det.set (sr, f, qd);
            s.ref.set (sr, f, 0.5);
            for (auto& e : s.eq) e.set (sr, f, s.spec.q);
        }
        s.det.reset(); s.ref.reset(); s.detHp.reset();
        for (auto& e : s.eq) e.reset();
        s.pn = s.pr = 0;
        s.gate = 0; s.cut = 0; s.gPrev = s.gNow = 1;
        if (resetLearning) { s.thr = 0; s.n = 0; }
        double tDet;
        switch (s.spec.kind)
        {
            case BandSpec::fizz:  tDet = 0.003; break;
            case BandSpec::harsh: tDet = 0.004; break;
            case BandSpec::mud:   tDet = 0.020; break;
            default:              tDet = std::clamp (4.0 / f, 0.003, 0.020); break;
        }
        s.aDet = 1.0 - std::exp (-1.0 / (tDet * sr));
    }

    void speeds (const Slot& s, double& attS, double& relS) const
    {
        switch (s.spec.kind)
        {
            case BandSpec::fizz:  attS = 0.004; relS = 0.080; break;
            case BandSpec::harsh: attS = 0.006; relS = 0.100; break;
            case BandSpec::mud:   attS = 0.030; relS = 0.250; break;
            default:
                if (s.spec.freq < 300)      { attS = 0.030; relS = 0.250; }
                else if (s.spec.freq < 800) { attS = 0.015; relS = 0.150; }
                else                        { attS = 0.008; relS = 0.110; }
        }
        const double m = std::clamp ((double) set.speed, 0.25, 4.0);
        attS *= m; relS *= m;
    }

    static double softKnee (double e, double w)
    {
        if (e <= -0.5 * w) return 0.0;
        if (e >=  0.5 * w) return e;
        const double t = e + 0.5 * w;
        return t * t / (2.0 * w);
    }

    void control()
    {
        const double dt = kTick / sr;
        bbSlow += (1.0 - std::exp (-dt / 0.05)) * (bbFast - bbSlow);
        const double lev = dbPow (bbSlow);
        peakHold = std::max (lev, peakHold - dt * 3.0);
        const bool playing = lev > -60.0 && lev > peakHold - 40.0;

        for (auto& s : slots)
        {
            if (! s.active) continue;
            const double ratio = dbPow (s.pn) - dbPow (s.pr);

            // threshold = the band's normal level relative to its surroundings (running median)
            if (playing && set.learning)
            {
                if (s.n == 0) s.thr = ratio;
                const double step = std::max (0.003, 0.3 / std::sqrt (1.0 + s.n * 0.01));
                s.thr += ratio > s.thr ? step : -step;
                ++s.n;
            }

            // Fixed problems are cut by how much they stick out on average, more on spikes.
            // (with no measured excess, a broad band only works on spikes above its normal level)
            const double offset = s.spec.residual > 0.5f ? -0.6 * std::min ((double) s.spec.residual, 8.0) : 2.0;
            const double conf = std::min (1.0, s.n / (0.5 * sr / kTick));
            double target = 0;
            if (s.spec.kind == BandSpec::noteRing)
            {
                // Only while one of its notes plays (MIDI from the track, or MIDI input).
                const bool on = notes.has (s.spec.note1) || notes.has (s.spec.note2);
                s.gate += (1.0 - std::exp (-dt / 0.01)) * ((on ? 1.0 : 0.0) - s.gate);
                if (playing && s.enabled && ! s.retiring)
                    target = std::min ((double) s.spec.maxCut, (double) s.spec.residual) * s.gate * set.amount;
            }
            else if (playing && s.enabled && ! s.retiring && s.n > 0)
            {
                const double over = softKnee (ratio - (s.thr + offset), 2.0);
                target = std::min (over, (double) s.spec.maxCut) * conf * set.amount;
            }
            target = std::min (target, 15.0);

            double attS, relS;
            speeds (s, attS, relS);
            const double a = 1.0 - std::exp (-dt / (target > s.cut ? attS : relS));
            s.cut += a * (target - s.cut);
            s.gPrev = s.gNow;
            s.gNow = std::pow (10.0, -s.cut / 20.0);

            if (s.retiring && s.cut < 0.02)
            {
                if (s.pending) { s.spec = s.target = s.next; s.enabled = true; configure (s, true); s.pending = false; s.retiring = false; }
                else           { s.active = false; s.retiring = false; s.cut = 0; s.gPrev = s.gNow = 1; }
            }
        }
    }

    double sr = 48000;
    Settings set;
    NoteMask notes;
    std::array<Slot, kMaxBands> slots;
    std::array<std::vector<float>, 2> delay;
    int look = 240, dpos = 0, tick = 0;
    SVF bbHp;
    double bbFast = 0, bbSlow = 0, peakHold = -120;
};

//==============================================================================
// Follow: chases resonances as they move. 8 bands per octave; each one compares its level
// with the octave around it and cuts what sticks out. The cuts are narrow fixed peaking
// filters whose gains move smoothly, so it stays clean.
class Follow
{
public:
    static constexpr int kBands = 56;            // 160 Hz .. ~20 kHz at 8 per octave
    static constexpr double kF0 = 160.0;
    static constexpr int kTick = 16;

    struct Params
    {
        bool  on = true;
        float depth = 6.0f;          // dB, the most a band may cut
        float sensitivity = 0.5f;    // 0..1: how little a peak must stick out to be cut
        float loHz = 1500.0f, hiHz = 16000.0f;
        float speed = 1.0f;          // as Settings::speed
    };

    static double bandHz (int b) { return kF0 * std::pow (2.0, b / 8.0); }

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        nb = 0;
        for (int b = 0; b < kBands; ++b)
        {
            const double f = bandHz (b);
            if (f > std::min (sr * 0.45, 20000.0)) break;
            det[(size_t) b].set (sr, f, 9.0);
            for (auto& e : eq[(size_t) b]) e.set (sr, f, 4.0);
            nb = b + 1;
        }
        reset();
    }
    void reset()
    {
        for (int b = 0; b < kBands; ++b)
        {
            det[(size_t) b].reset();
            for (auto& e : eq[(size_t) b]) e.reset();
            pw[(size_t) b] = 1.0e-12; cut[(size_t) b] = 0; gPrev[(size_t) b] = gNow[(size_t) b] = 1;
        }
        tick = 0; bbFast = bbSlow = 0; peakHold = -120;
    }
    void setParams (const Params& p) { prm = p; }

    // Current cut of each band (dB, positive) for the display.
    float bandCut (int b) const { return b < nb ? (float) cut[(size_t) b] : 0.0f; }
    int numBands() const { return nb; }

    void process (float* const* ch, int numCh, int n, bool listenOnly = false)
    {
        numCh = std::min (numCh, 2);
        const double aDet = 1.0 - std::exp (-1.0 / (0.003 * sr));
        for (int i = 0; i < n; ++i)
        {
            const double mono = numCh > 1 ? 0.5 * ((double) ch[0][i] + ch[1][i]) : ch[0][i];
            bbFast += 0.002 * (mono * mono - bbFast);
            for (int b = 0; b < nb; ++b)
            {
                const double v = det[(size_t) b].bandNorm (mono);
                pw[(size_t) b] += aDet * (v * v - pw[(size_t) b]);
            }
            if (++tick >= kTick) { tick = 0; control(); }
            const double frac = (double) (tick + 1) / kTick;

            for (int c = 0; c < numCh; ++c)
            {
                const double x = ch[c][i];
                double y = x;
                for (int b = 0; b < nb; ++b)
                {
                    const double g = gPrev[(size_t) b] + (gNow[(size_t) b] - gPrev[(size_t) b]) * frac;
                    y += (g - 1.0) * eq[(size_t) b][(size_t) c].bandNorm (y);
                }
                ch[c][i] = (float) (listenOnly ? y - x : y);
            }
        }
    }

private:
    void control()
    {
        const double dt = kTick / sr;
        bbSlow += (1.0 - std::exp (-dt / 0.05)) * (bbFast - bbSlow);
        const double lev = dbPow (bbSlow);
        peakHold = std::max (lev, peakHold - dt * 3.0);
        const bool playing = lev > -65.0 && lev > peakHold - 45.0;

        std::array<double, kBands> db {};
        for (int b = 0; b < nb; ++b) db[(size_t) b] = dbPow (pw[(size_t) b]);

        // how far a band must stick out above the octave around it before it is cut
        const double thresh = 8.0 - 6.0 * std::clamp ((double) prm.sensitivity, 0.0, 1.0);   // 8 dB .. 2 dB
        const double m = std::clamp ((double) prm.speed, 0.25, 4.0);
        const double att = 0.003 * m, rel = 0.060 * m;

        for (int b = 0; b < nb; ++b)
        {
            double target = 0;
            if (prm.on && playing)
            {
                // reference: mean of the bands within one octave on each side, not counting the 3 nearest
                std::array<double, 16> nbh {}; int k = 0;
                for (int j = b - 8; j <= b + 8; ++j)
                    if (j >= 0 && j < nb && std::abs (j - b) > 2) nbh[(size_t) k++] = db[(size_t) j];
                double ref = db[(size_t) b];
                if (k > 0)
                {
                    // the median: one loud neighbour (another resonance) does not lift the reference
                    std::nth_element (nbh.begin(), nbh.begin() + k / 2, nbh.begin() + k);
                    ref = nbh[(size_t) (k / 2)];
                }
                const double over = db[(size_t) b] - ref - thresh;
                // range, with a half-octave fade at each end
                const double f = bandHz (b);
                const double inLo = std::clamp (std::log2 (f / prm.loHz) * 2.0 + 1.0, 0.0, 1.0);
                const double inHi = std::clamp (std::log2 (prm.hiHz / f) * 2.0 + 1.0, 0.0, 1.0);
                if (over > 0) target = std::min ((double) prm.depth, over) * inLo * inHi;
            }
            auto& c = cut[(size_t) b];
            c += (1.0 - std::exp (-dt / (target > c ? att : rel))) * (target - c);
            gPrev[(size_t) b] = gNow[(size_t) b];
            gNow[(size_t) b] = std::pow (10.0, -c / 20.0);
        }
    }

    double sr = 48000;
    int nb = 0, tick = 0;
    Params prm;
    std::array<SVF, kBands> det;
    std::array<std::array<SVF, 2>, kBands> eq;
    std::array<double, kBands> pw {}, cut {}, gPrev {}, gNow {};
    double bbFast = 0, bbSlow = 0, peakHold = -120;
};
} // namespace st
