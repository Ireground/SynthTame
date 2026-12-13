#pragma once
// SynthTame - synth analysis. Runs on a background thread. No JUCE dependency, so it can be tested offline.
//
// What it looks for (long-term average spectrum, 1/24 octave):
//  * Whistles / resonances: narrow peaks that stick out of the spectrum around them.
//  * Note rings: peaks that only appear while certain MIDI notes play (chords included).
//  * Mud: too much 150-500 Hz compared with a normal synth tilt.
//  * Harshness: too much 2-5 kHz (steady or in spikes).
//  * Fizz: too much above 6 kHz (steady or in spikes) - the supersaw headache.

#include <vector>
#include <array>
#include <complex>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <cstring>

namespace st
{
constexpr double kPi = 3.14159265358979323846;

inline double dbPow (double p) { return 10.0 * std::log10 (p + 1.0e-20); }
inline double midiHz (double m) { return 440.0 * std::pow (2.0, (m - 69.0) / 12.0); }

inline const char* pcName (int pc)
{
    static const char* n[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return n[((pc % 12) + 12) % 12];
}

// Notes held right now: one bit per MIDI note.
struct NoteMask
{
    uint64_t w[2] {};
    bool has (int n) const { return n >= 0 && n < 128 && ((w[n >> 6] >> (n & 63)) & 1u); }
    void set (int n)       { if (n >= 0 && n < 128) w[n >> 6] |= (uint64_t) 1 << (n & 63); }
    void clear (int n)     { if (n >= 0 && n < 128) w[n >> 6] &= ~((uint64_t) 1 << (n & 63)); }
    bool any() const       { return (w[0] | w[1]) != 0; }
};

//==============================================================================
struct BandSpec
{
    enum Type { bell = 0, highShelf = 1 };
    enum Kind { noteRing = 0, peak = 1, harsh = 2, fizz = 3, mud = 4 };

    int   type = bell;
    int   kind = peak;
    float freq = 1000.0f;   // Hz
    float q = 4.0f;
    float maxCut = 6.0f;    // dB, positive
    float residual = 0.0f;  // dB of excess (how much it sticks out)
    int   note1 = -1, note2 = -1, harmonic = 0;   // note rings: the MIDI notes that make it ring
};

struct AnalysisResult
{
    static constexpr int kMax = 10;
    int numBands = 0;
    std::array<BandSpec, kMax> bands {};
};

//==============================================================================
class FFT
{
public:
    void prepare (int n)
    {
        N = n;
        tw.resize ((size_t) n / 2);
        for (int i = 0; i < n / 2; ++i)
            tw[(size_t) i] = std::polar (1.0, -2.0 * kPi * i / n);
        rev.resize ((size_t) n);
        int bits = 0;
        while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev[(size_t) i] = r;
        }
    }

    void perform (std::vector<std::complex<double>>& a) const
    {
        for (int i = 0; i < N; ++i)
            if (i < rev[(size_t) i]) std::swap (a[(size_t) i], a[(size_t) rev[(size_t) i]]);
        for (int len = 2; len <= N; len <<= 1)
        {
            const int step = N / len;
            for (int i = 0; i < N; i += len)
                for (int j = 0; j < len / 2; ++j)
                {
                    const auto w = tw[(size_t) (j * step)];
                    const auto u = a[(size_t) (i + j)];
                    const auto v = a[(size_t) (i + j + len / 2)] * w;
                    a[(size_t) (i + j)] = u + v;
                    a[(size_t) (i + j + len / 2)] = u - v;
                }
        }
    }

private:
    int N = 0;
    std::vector<std::complex<double>> tw;
    std::vector<int> rev;
};

//==============================================================================
class Analyzer
{
public:
    static constexpr int MAXB = 256, NOTE0 = 12, NN = 108;   // notes C0..B8
    static constexpr double kTilt = 4.5;                     // dB per octave a typical synth part falls by

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        N = sr > 64000 ? 8192 : 4096;
        hop = N / 2;
        fft.prepare (N);
        buf.assign ((size_t) N, {});
        ring.assign ((size_t) N, 0.0f);
        win.resize ((size_t) N);
        for (int i = 0; i < N; ++i) win[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * kPi * i / (N - 1));
        P.assign ((size_t) N / 2 + 1, 0.0);

        const double df = sr / N;
        nb = 0;
        for (int i = 0; i < MAXB; ++i)
        {
            const double c = fmin * std::pow (2.0, i / 24.0);
            if (c >= std::min (sr * 0.45, 18000.0)) break;
            cen[(size_t) i] = c;
            blo[(size_t) i] = (int) std::ceil (c * std::pow (2.0, -1.0 / 48.0) / df);
            bhi[(size_t) i] = (int) std::floor (c * std::pow (2.0, 1.0 / 48.0) / df);
            bwid[(size_t) i] = c * (std::pow (2.0, 1.0 / 48.0) - std::pow (2.0, -1.0 / 48.0)) / df;
            nb = i + 1;
        }
        reset();
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        pos = 0; fill = 0; hopCount = 0;
        sng.fill (0.0); songn = 0;
        for (auto& n : nsng) n.fill (0.0);
        ncs.fill (0.0);
        for (auto& h : evh) h.fill (0.0);
        evhn.fill (0.0);
        activeFrames = 0;
        notes = {};
    }

    void setNotes (const NoteMask& m) { notes = m; }

    void push (const float* x, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            ring[(size_t) pos] = x[i];
            pos = (pos + 1) % N;
            if (fill < N) ++fill;
            if (++hopCount >= hop)
            {
                hopCount = 0;
                if (fill >= N) frame();
            }
        }
    }

    double activeSeconds() const { return activeFrames * hop / sr; }

    bool analyze (AnalysisResult& out) const
    {
        out = {};
        if (activeSeconds() < 4.0 || songn <= 0) return false;
        const double W = songn;

        std::array<double, MAXB> L {};
        for (int b = 0; b < nb; ++b) L[(size_t) b] = dbPow (sng[(size_t) b] / W / bwid[(size_t) b]);

        // ---- peaks: fine smoothing minus 1-octave trend
        struct Peak { double f = 0, r = 0; int b = 0; };
        std::vector<Peak> peaks;
        for (int b = 6; b < nb - 6; ++b)
        {
            const double f = cen[(size_t) b];
            if (f < 150.0 || f > 14000.0) continue;
            const double r = resid (L, b);
            if (r < 3.0) continue;
            bool ok = true;
            for (int j = b - sep + 1; j <= b + sep - 1; ++j)
                if (j != b && j >= 0 && j < nb && resid (L, j) > r) ok = false;
            if (! ok) continue;
            peaks.push_back ({ f, r, b });
        }
        std::sort (peaks.begin(), peaks.end(), [] (const Peak& a, const Peak& c) { return a.r > c.r; });

        // ---- which notes were played, and how often
        double ct = 0;
        for (int n = 0; n < NN; ++n) ct += ncs[(size_t) n];

        int nPeak = 0;
        for (const auto& pk : peaks)
        {
            if (out.numBands >= 6) break;
            BandSpec s;
            s.type = BandSpec::bell;
            s.freq = (float) pk.f;
            s.q = pk.f < 400 ? 3.0f : (pk.f < 2000 ? 4.5f : 6.0f);

            // note ring? compare the peak with and without each note
            int bestN = -1, secondN = -1, bestH = 0; double bestEx = 0, secondEx = 0;
            if (ct > 0)
                for (int n = 0; n < NN; ++n)
                {
                    const double c = ncs[(size_t) n];
                    if (c < std::max (8.0, ct * 0.02) || W - c < 8.0) continue;
                    const double f0 = midiHz (n + NOTE0);
                    int h = 0;
                    for (int k = 2; k <= 8 && h == 0; ++k)
                        if (std::abs (1200.0 * std::log2 (k * f0 / pk.f)) < 60.0) h = k;
                    if (h == 0) continue;
                    // How much more this harmonic sticks out while the note plays. A normal note lifts all its
                    // harmonics, and every note lifts its own h-th harmonic, so the lift is compared with both:
                    // the note's other harmonics, and the same harmonic of the other notes.
                    auto lift = [&] (int note, int bb)
                    {
                        const double cn = ncs[(size_t) note];
                        std::array<double, MAXB> Lw {}, Lo {};
                        const int lo = std::max (0, bb - 30), hi = std::min (nb - 1, bb + 30);
                        for (int j = lo; j <= hi; ++j)
                        {
                            Lw[(size_t) j] = dbPow (nsng[(size_t) note][(size_t) j] / cn / bwid[(size_t) j]);
                            Lo[(size_t) j] = dbPow (std::max (0.0, sng[(size_t) j] - nsng[(size_t) note][(size_t) j]) / (W - cn) / bwid[(size_t) j]);
                        }
                        return resid (Lw, bb) - resid (Lo, bb);
                    };
                    auto bandOf = [&] (double hz) { return (int) std::lround (24.0 * std::log2 (hz / fmin)); };
                    auto median = [] (std::vector<double>& v) { std::nth_element (v.begin(), v.begin() + (long) v.size() / 2, v.end()); return v[v.size() / 2]; };

                    std::vector<double> sameNote, sameHarm;
                    for (int k = 2; k <= 10; ++k)
                    {
                        const double fk = k * f0;
                        const int bk = bandOf (fk);
                        if (k == h || fk > 14000.0 || bk < 6 || bk >= nb - 6 || std::abs (bk - pk.b) <= 2) continue;
                        sameNote.push_back (lift (n, bk));
                    }
                    for (int m = 0; m < NN; ++m)
                    {
                        if (m == n || ncs[(size_t) m] < std::max (8.0, ct * 0.02) || W - ncs[(size_t) m] < 8.0) continue;
                        const int bm = bandOf (midiHz (m + NOTE0) * h);
                        if (bm < 6 || bm >= nb - 6 || std::abs (bm - pk.b) <= 2) continue;
                        sameHarm.push_back (lift (m, bm));
                    }
                    if (sameNote.size() < 3 || sameHarm.size() < 2) continue;
                    const double l = lift (n, pk.b);
                    const double ex = std::min (l - median (sameNote), l - median (sameHarm));
                    if (ex > bestEx) { secondEx = bestEx; secondN = bestN; bestEx = ex; bestN = n; bestH = h; }
                    else if (ex > secondEx) { secondEx = ex; secondN = n; }
                }

            if (bestN >= 0 && bestEx >= 4.5 && pk.f >= 300.0)
            {
                s.kind = BandSpec::noteRing;
                s.note1 = bestN + NOTE0;
                s.note2 = (secondN >= 0 && secondEx >= bestEx * 0.6) ? secondN + NOTE0 : -1;
                s.harmonic = bestH;
                s.residual = (float) std::max (pk.r, bestEx);
                s.maxCut = (float) std::min (9.0, std::max (3.0, std::round ((double) s.residual)));
            }
            else
            {
                // Below 1 kHz a lasting peak is mostly the part's own notes, not a resonance (mud covers the lows).
                if (pk.r < 4.0 || nPeak >= 4 || pk.f < 1000.0) continue;
                // A resonance is wider than a single harmonic line: it covers a few bands of the spectrum.
                {
                    const double top = L[(size_t) pk.b] - meanRange (L, pk.b - 24, pk.b + 24);
                    int w = 1;
                    for (int j = pk.b - 1; j >= std::max (0, pk.b - 6) && L[(size_t) j] - meanRange (L, j - 24, j + 24) >= top - 3.0; --j) ++w;
                    for (int j = pk.b + 1; j <= std::min (nb - 1, pk.b + 6) && L[(size_t) j] - meanRange (L, j - 24, j + 24) >= top - 3.0; ++j) ++w;
                    if (w < 2) continue;
                }
                // With MIDI: a harmonic of a note that plays most of the time is the note, not a problem.
                if (ct > 0)
                {
                    bool harmonicOfNote = false;
                    for (int n = 0; n < NN && ! harmonicOfNote; ++n)
                        if (ncs[(size_t) n] >= W * 0.15)
                            for (int k = 1; k <= 16; ++k)
                                if (std::abs (1200.0 * std::log2 (k * midiHz (n + NOTE0) / pk.f)) < 40.0) { harmonicOfNote = true; break; }
                    if (harmonicOfNote) continue;
                }
                s.kind = BandSpec::peak;
                s.residual = (float) pk.r;
                s.maxCut = (float) std::min (8.0, std::max (3.0, std::round (pk.r)));
                ++nPeak;
            }
            out.bands[(size_t) out.numBands++] = s;
        }

        // ---- broad balance against a normal synth tilt (reference: 500 Hz - 2 kHz)
        const double ref = meanDb (L, 500.0, 2000.0), refC = 1000.0;
        auto excess = [&] (double lo, double hi)
        {
            const double c = std::sqrt (lo * hi);
            return meanDb (L, lo, hi) - (ref - kTilt * std::log2 (c / refC));
        };
        auto spikes = [&] (int e, double& spike, double& pct)
        {
            spike = 0; pct = 0;
            if (evhn[(size_t) e] <= 10) return;
            double cum = 0; int lo = -1, hi = -1;
            for (int i = 0; i < 240; ++i)
            {
                cum += evh[(size_t) e][(size_t) i];
                if (lo < 0 && cum >= evhn[(size_t) e] * 0.5) lo = i;
                if (hi < 0 && cum >= evhn[(size_t) e] * 0.95) hi = i;
            }
            spike = (hi - lo) * 0.25;
            double cnt = 0;
            for (int i = std::min (239, lo + 24); i < 240; ++i) cnt += evh[(size_t) e][(size_t) i];
            pct = 100.0 * cnt / evhn[(size_t) e];
        };

        {   // mud
            const double ex = excess (150.0, 500.0);
            if (ex >= 3.0 && out.numBands < AnalysisResult::kMax)
            {
                // centre on the biggest bump in that range
                double best = -1e9; double fc = 270.0;
                for (int b = 0; b < nb; ++b)
                    if (cen[(size_t) b] >= 150 && cen[(size_t) b] <= 500)
                    {
                        const double v = meanRange (L, b - 6, b + 6);
                        if (v > best) { best = v; fc = cen[(size_t) b]; }
                    }
                BandSpec s;
                s.type = BandSpec::bell; s.kind = BandSpec::mud;
                s.freq = (float) fc; s.q = 0.9f;
                s.residual = (float) ex;
                s.maxCut = (float) std::min (6.0, std::max (3.0, std::round (ex)));
                out.bands[(size_t) out.numBands++] = s;
            }
        }
        {   // harshness 2-5 kHz: always learned for synths; how hard it works comes from the measurements
            double sp, pct;
            spikes (0, sp, pct);
            const double ex = excess (2000.0, 5000.0);
            if (out.numBands < AnalysisResult::kMax)
            {
                double best = -1e9; double fc = 3200.0;
                for (int b = 0; b < nb; ++b)
                    if (cen[(size_t) b] >= 2000 && cen[(size_t) b] <= 5000)
                    {
                        const double v = meanRange (L, b - 4, b + 4) + kTilt * std::log2 (cen[(size_t) b] / 1000.0);
                        if (v > best) { best = v; fc = cen[(size_t) b]; }
                    }
                BandSpec s;
                s.type = BandSpec::bell; s.kind = BandSpec::harsh;
                s.freq = (float) (std::round (fc / 100.0) * 100.0); s.q = 1.4f;
                s.residual = (float) std::max ({ 0.0, ex, sp / 2.0 - 2.0 });
                s.maxCut = (float) std::clamp (4.0 + std::round (s.residual), 4.0, 8.0);
                out.bands[(size_t) out.numBands++] = s;
            }
        }
        {   // fizz above 6 kHz: always learned for synths
            double sp, pct;
            spikes (1, sp, pct);
            const double ex = excess (6000.0, 14000.0);
            if (out.numBands < AnalysisResult::kMax)
            {
                BandSpec s;
                s.type = BandSpec::highShelf; s.kind = BandSpec::fizz;
                s.freq = 6500.0f; s.q = 0.7f;
                s.residual = (float) std::max ({ 0.0, ex + 2.0, sp / 2.0 - 2.0 });
                s.maxCut = (float) std::clamp (4.0 + std::round (s.residual), 4.0, 9.0);
                out.bands[(size_t) out.numBands++] = s;
            }
        }
        return true;
    }

private:
    double resid (const std::array<double, MAXB>& L, int b) const
    {
        return meanRange (L, b - 1, b + 1) - meanRange (L, b - 24, b + 24);
    }
    double meanRange (const std::array<double, MAXB>& L, int a, int c) const
    {
        a = std::max (0, a); c = std::min (nb - 1, c);
        double s = 0; int n = 0;
        for (int j = a; j <= c; ++j) { s += L[(size_t) j]; ++n; }
        return n > 0 ? s / n : 0.0;
    }
    double meanDb (const std::array<double, MAXB>& L, double lo, double hi) const
    {
        double s = 0; int n = 0;
        for (int b = 0; b < nb; ++b) if (cen[(size_t) b] >= lo && cen[(size_t) b] <= hi) { s += L[(size_t) b]; ++n; }
        return n > 0 ? s / n : -200.0;
    }

    void frame()
    {
        double ms = 0;
        for (int i = 0; i < N; ++i)
        {
            const double m = ring[(size_t) ((pos + i) % N)];
            buf[(size_t) i] = { m * win[(size_t) i], 0.0 };
            ms += m * m;
        }
        ms /= N;
        if (ms <= 1.0e-6) return;   // below about -60 dBFS

        fft.perform (buf);
        for (int k = 0; k <= N / 2; ++k) P[(size_t) k] = std::norm (buf[(size_t) k]);

        std::array<double, MAXB> fb {};
        double et = 0;
        for (int b = 0; b < nb; ++b)
        {
            double m;
            if (bhi[(size_t) b] >= blo[(size_t) b])
            {
                m = 0;
                for (int k = blo[(size_t) b]; k <= bhi[(size_t) b]; ++k) m += P[(size_t) k];
                m /= (bhi[(size_t) b] - blo[(size_t) b] + 1);
            }
            else
            {
                const double fi = cen[(size_t) b] / (sr / N);
                const int k0 = (int) fi; const double fr = fi - k0;
                m = P[(size_t) k0] * (1 - fr) + P[(size_t) k0 + 1] * fr;
            }
            fb[(size_t) b] = m * bwid[(size_t) b];
            if (cen[(size_t) b] >= 150 && cen[(size_t) b] <= 12000) et += fb[(size_t) b];
        }

        songn += 1;
        ++activeFrames;
        for (int b = 0; b < nb; ++b) sng[(size_t) b] += fb[(size_t) b];
        if (notes.any())
            for (int n = 0; n < NN; ++n)
                if (notes.has (n + NOTE0))
                {
                    ncs[(size_t) n] += 1;
                    for (int b = 0; b < nb; ++b) nsng[(size_t) n][(size_t) b] += fb[(size_t) b];
                }

        const double fdb = dbPow (et);
        static constexpr double elo[2] = { 2000.0, 6000.0 }, ehi[2] = { 5000.0, 16000.0 };
        for (int e = 0; e < 2; ++e)
        {
            double ee = 0;
            for (int b = 0; b < nb; ++b) if (cen[(size_t) b] >= elo[e] && cen[(size_t) b] < ehi[e]) ee += fb[(size_t) b];
            const double ratio = dbPow (ee) - fdb;
            if (ratio > -59)
            {
                const int bin = std::clamp ((int) std::floor ((ratio + 60) * 4), 0, 239);
                evh[(size_t) e][(size_t) bin] += 1;
                evhn[(size_t) e] += 1;
            }
        }
    }

    int sep = 4;
    double sr = 48000, fmin = 60.0;
    int N = 4096, hop = 2048, nb = 0;
    FFT fft;
    std::vector<std::complex<double>> buf;
    std::vector<float> ring;
    std::vector<double> win, P;
    int pos = 0, fill = 0, hopCount = 0;
    std::array<double, MAXB> cen {}, bwid {};
    std::array<int, MAXB> blo {}, bhi {};
    std::array<double, MAXB> sng {};
    double songn = 0;
    std::array<std::array<double, MAXB>, NN> nsng {};
    std::array<double, NN> ncs {};
    std::array<std::array<double, 240>, 2> evh {};
    std::array<double, 2> evhn {};
    long activeFrames = 0;
    NoteMask notes;
};

//==============================================================================
// Joins several analyses (the whole song plus its sections) into one set of bands.
// A problem found in any section is kept, judged by how strong it is where it shows up.
inline AnalysisResult mergeResults (const AnalysisResult& whole, const std::vector<AnalysisResult>& parts)
{
    std::vector<BandSpec> res, broad;
    auto addTo = [] (std::vector<BandSpec>& list, const BandSpec& b, double octaves, bool byKind)
    {
        for (auto& e : list)
            if (e.type == b.type && (byKind ? e.kind == b.kind : std::abs (std::log2 (e.freq / b.freq)) < octaves))
            {
                if (b.residual > e.residual) e = b;
                return;
            }
        list.push_back (b);
    };
    auto take = [&] (const AnalysisResult& r)
    {
        for (int i = 0; i < r.numBands; ++i)
        {
            const auto& b = r.bands[(size_t) i];
            if (b.kind == BandSpec::harsh || b.kind == BandSpec::fizz || b.kind == BandSpec::mud) addTo (broad, b, 0, true);
            else addTo (res, b, 1.0 / 6.0, false);
        }
    };
    take (whole);
    for (auto& r : parts) take (r);

    auto byStrength = [] (const BandSpec& a, const BandSpec& b) { return a.residual > b.residual; };
    std::sort (res.begin(), res.end(), byStrength);

    AnalysisResult out;
    const int maxRes = AnalysisResult::kMax - (int) broad.size();
    for (size_t i = 0; i < res.size() && (int) i < maxRes; ++i) out.bands[(size_t) out.numBands++] = res[i];
    for (auto& b : broad) out.bands[(size_t) out.numBands++] = b;
    return out;
}
} // namespace st
