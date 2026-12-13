#pragma once
// SynthTame - learn a whole song in one go, from audio read straight off the track.
// No JUCE dependency, so it can be tested offline.
//  1. The whole part is analysed, and so is every 30-second section on its own.
//  2. The results are joined: a problem found in one section only is still kept.
//  3. A private engine plays the part through those bands with Learn on, so each band
//     learns its normal level exactly as it would during playback.

#include "Engine.h"
#include <atomic>
#include <memory>

namespace st
{
struct WholeSongResult
{
    std::array<BandInfo, Engine::kMaxBands> bands {};
    float seconds = 0.0f;
    int numBands = 0;
};

inline bool analyseWholeSong (const std::vector<float>& x, double sr, WholeSongResult& out,
                              const std::atomic<bool>& cancel, std::atomic<float>& progress,
                              float progressFrom, float progressTo)
{
    out = {};
    if (x.empty() || sr <= 0) return false;
    const size_t n = x.size();
    const size_t sectionLen = (size_t) (sr * 30.0);
    const size_t block = 4096;
    auto prog = [&] (float f) { progress.store (progressFrom + (progressTo - progressFrom) * f); };

    auto whole = std::make_unique<Analyzer>();
    auto section = std::make_unique<Analyzer>();
    whole->prepare (sr);
    section->prepare (sr);
    std::vector<AnalysisResult> parts;
    size_t inSection = 0;

    for (size_t p = 0; p < n; p += block)
    {
        if (cancel.load()) return false;
        const int len = (int) std::min (block, n - p);
        whole->push (x.data() + p, len);
        section->push (x.data() + p, len);
        inSection += (size_t) len;
        if (inSection >= sectionLen || p + (size_t) len >= n)
        {
            AnalysisResult r;
            if (section->activeSeconds() >= 6.0 && section->analyze (r)) parts.push_back (r);
            section->reset();
            inSection = 0;
        }
        prog (0.4f * (float) (p + (size_t) len) / (float) n);
    }

    AnalysisResult wr;
    const bool haveWhole = whole->analyze (wr);
    if (! haveWhole && parts.empty()) return false;
    const AnalysisResult merged = mergeResults (haveWhole ? wr : AnalysisResult(), parts);
    out.seconds = (float) whole->activeSeconds();

    auto eng = std::make_unique<Engine>();
    eng->prepare (sr);
    Settings s;
    s.learning = true;
    eng->setSettings (s);
    eng->applyAnalysis (merged);

    std::vector<float> tmp (block);
    for (size_t p = 0; p < n; p += block)
    {
        if (cancel.load()) return false;
        const int len = (int) std::min (block, n - p);
        std::copy (x.begin() + (long) p, x.begin() + (long) (p + (size_t) len), tmp.begin());
        float* ch[1] = { tmp.data() };
        eng->process (ch, 1, len);
        prog (0.4f + 0.6f * (float) (p + (size_t) len) / (float) n);
    }

    for (int i = 0; i < Engine::kMaxBands; ++i)
    {
        out.bands[(size_t) i] = eng->info (i);
        if (out.bands[(size_t) i].active) ++out.numBands;
    }
    prog (1.0f);
    return true;
}
} // namespace st
