#pragma once
// Talks to REAPER through its VST3 extension. Lets SynthTame read the audio items of its
// own track (Learn whole song, for synths already rendered to audio) and the MIDI notes of
// its track (note-aware cuts). In other hosts this simply does nothing.

#include <juce_core/juce_core.h>
#include <vector>

namespace Steinberg { class FUnknown; }

class ReaperBridge
{
public:
    ReaperBridge() = default;
    ~ReaperBridge();

    void setHostContext (Steinberg::FUnknown* hostContext);
    bool isReaper() const noexcept { return host != nullptr; }

    // ---- audio items of this track (before the track's FX). Message thread only.
    bool begin (double sampleRate, juce::String& error);
    bool read (std::vector<float>& left, std::vector<float>& right, double secondsPerCall);   // false when finished
    float progress() const;
    void end();

    // ---- MIDI notes of this track's items, in project seconds. Message thread only.
    struct Note { double start, end; int pitch; };
    bool readNotes (std::vector<Note>& out, int maxNotes) const;

private:
    void* host = nullptr;   // reaper::IReaperHostApplication*
    void* accessor = nullptr;
    double rate = 48000, t0 = 0, t1 = 0, pos = 0;
    std::vector<double> buf;
    JUCE_DECLARE_NON_COPYABLE (ReaperBridge)
};
