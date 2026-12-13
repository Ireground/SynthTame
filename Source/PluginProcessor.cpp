#include "PluginProcessor.h"
#include "PluginEditor.h"

using APVTS = juce::AudioProcessorValueTreeState;

//==============================================================================
void AnalysisThread::run()
{
    std::vector<float> tL (8192), tR (8192), a (8192), b (8192);
    int sinceAnalysis = 0;
    bool wasLearning = false, sawMs = false;

    while (! threadShouldExit())
    {
        wait (25);

        if (proc.learnResetRequest.exchange (false))
        {
            proc.fifo.reset();
            proc.maskFifo.reset();
            for (auto& an : proc.analyzers) an.reset();
            for (auto& an : proc.segAnalyzers) an.reset();
            sinceAnalysis = 0;
            sawMs = false;
            proc.voicedSeconds.store (0.0f);
        }

        const bool learningNow = proc.learning.load();
        const bool whole = learningNow && proc.learnMode.load() == SynthTameProcessor::modeWhole;

        // ---- take in what the audio thread recorded, block by block, with the notes held
        while (proc.maskFifo.getNumReady() > 0)
        {
            int s1, n1, s2, n2;
            proc.maskFifo.prepareToRead (1, s1, n1, s2, n2);
            const auto e = proc.maskBuf[(size_t) (n1 > 0 ? s1 : s2)];
            proc.maskFifo.finishedRead (n1 + n2);

            int left = std::min (e.n, proc.fifo.getNumReady());
            for (auto& an : proc.analyzers) an.setNotes (e.m);
            for (auto& an : proc.segAnalyzers) an.setNotes (e.m);
            if (e.ms) sawMs = true;
            while (left > 0)
            {
                const int n = std::min (left, (int) tL.size());
                int f1, m1, f2, m2;
                proc.fifo.prepareToRead (n, f1, m1, f2, m2);
                if (m1 > 0) { std::copy (proc.fifoL.begin() + f1, proc.fifoL.begin() + f1 + m1, tL.begin()); std::copy (proc.fifoR.begin() + f1, proc.fifoR.begin() + f1 + m1, tR.begin()); }
                if (m2 > 0) { std::copy (proc.fifoL.begin() + f2, proc.fifoL.begin() + f2 + m2, tL.begin() + m1); std::copy (proc.fifoR.begin() + f2, proc.fifoR.begin() + f2 + m2, tR.begin() + m1); }
                proc.fifo.finishedRead (m1 + m2);
                const int got = m1 + m2;
                if (got <= 0) break;
                for (int i = 0; i < got; ++i)
                {
                    a[(size_t) i] = e.ms ? 0.5f * (tL[(size_t) i] + tR[(size_t) i]) : 0.5f * (tL[(size_t) i] + tR[(size_t) i]);
                    b[(size_t) i] = 0.5f * (tL[(size_t) i] - tR[(size_t) i]);
                }
                proc.analyzers[0].push (a.data(), got);
                if (whole) proc.segAnalyzers[0].push (a.data(), got);
                if (e.ms)
                {
                    proc.analyzers[1].push (b.data(), got);
                    if (whole) proc.segAnalyzers[1].push (b.data(), got);
                }
                sinceAnalysis += got;
                left -= got;
            }
        }
        proc.voicedSeconds.store ((float) proc.analyzers[0].activeSeconds());

        auto publish = [this] (const st::AnalysisResult* r0, const st::AnalysisResult* r1, bool lockAfter, bool final)
        {
            const juce::SpinLock::ScopedLockType sl (proc.resultLock);
            proc.pendingHas[0] = r0 != nullptr; if (r0 != nullptr) proc.pendingResult[0] = *r0;
            proc.pendingHas[1] = r1 != nullptr; if (r1 != nullptr) proc.pendingResult[1] = *r1;
            proc.pendingLockAfter = lockAfter;
            proc.pendingFinal = final;
            proc.resultVersion.fetch_add (1);
        };

        const bool finish = proc.learnFinishRequest.exchange (false);
        if (finish || (wasLearning && ! learningNow))
        {
            sinceAnalysis = 0;
            st::AnalysisResult r0, r1;
            const bool h0 = proc.analyzers[0].analyze (r0);
            const bool h1 = sawMs && proc.analyzers[1].analyze (r1);
            publish (h0 ? &r0 : nullptr, h1 ? &r1 : nullptr, false, true);
        }
        else if (learningNow && sinceAnalysis >= (int) proc.sr)
        {
            sinceAnalysis = 0;
            st::AnalysisResult r0, r1;
            if (whole)
            {
                // Whole song while listening: learn 30 s sections one after another, keeping each one's bands.
                const bool sectionDone = proc.segAnalyzers[0].activeSeconds() >= 30.0;
                const bool h0 = proc.segAnalyzers[0].analyze (r0);
                const bool h1 = sawMs && proc.segAnalyzers[1].analyze (r1);
                if (h0 || h1) publish (h0 ? &r0 : nullptr, h1 ? &r1 : nullptr, sectionDone, false);
                if (sectionDone) for (auto& an : proc.segAnalyzers) an.reset();
            }
            else
            {
                const bool h0 = proc.analyzers[0].analyze (r0);
                const bool h1 = sawMs && proc.analyzers[1].analyze (r1);
                if (h0 || h1) publish (h0 ? &r0 : nullptr, h1 ? &r1 : nullptr, false, false);
            }
        }
        wasLearning = learningNow;
    }
}

//==============================================================================
void WholeSongThread::run()
{
    const int lanes = proc.wholeMs ? 2 : 1;
    std::vector<float> x;
    bool any = false, failed = false;
    float seconds = 0;
    std::array<st::WholeSongResult, 2> res;
    for (int lane = 0; lane < lanes && ! proc.wholeCancel.load(); ++lane)
    {
        x.resize (proc.wholeL.size());
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = lane == 0 ? 0.5f * (proc.wholeL[i] + proc.wholeR[i]) : 0.5f * (proc.wholeL[i] - proc.wholeR[i]);
        const float from = 0.25f + 0.75f * (float) lane / (float) lanes, to = 0.25f + 0.75f * (float) (lane + 1) / (float) lanes;
        if (st::analyseWholeSong (x, proc.sr, res[(size_t) lane], proc.wholeCancel, proc.wholeProgress, from, to))
        {
            any = any || res[(size_t) lane].numBands > 0;
            if (lane == 0) seconds = res[0].seconds;
        }
        else if (lane == 0) failed = true;
    }
    proc.wholeL.clear(); proc.wholeL.shrink_to_fit();
    proc.wholeR.clear(); proc.wholeR.shrink_to_fit();
    if (proc.wholeCancel.load()) { proc.wholeState.store (SynthTameProcessor::wholeIdle); return; }

    if (failed)
        proc.setWholeMessage ("Whole song: not enough sound on this track (it needs at least a few seconds).");
    else
    {
        for (int lane = 0; lane < lanes; ++lane) proc.publishBands (lane, res[(size_t) lane].bands);
        proc.setWholeMessage (any ? juce::String() : juce::String ("Whole song: nothing strong enough to correct. Follow still works live."));
    }
    proc.voicedSeconds.store (seconds);
    proc.wholeState.store (SynthTameProcessor::wholeIdle);
}

//==============================================================================
APVTS::ParameterLayout SynthTameProcessor::createLayout()
{
    using namespace juce;
    APVTS::ParameterLayout l;
    auto hz = [] (float lo, float hi) { NormalisableRange<float> r (lo, hi, 1.0f); r.setSkewForCentre (std::sqrt (lo * hi)); return r; };
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "amount", 1 }, "Amount", NormalisableRange<float> (0.0f, 150.0f, 0.1f), 100.0f,
                                                  AudioParameterFloatAttributes().withLabel ("%")));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "speed", 1 }, "Speed", StringArray { "Smooth", "Normal", "Fast" }, 1));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "ms", 1 }, "Mid/Side", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "follow", 1 }, "Follow", true));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "depth", 1 }, "Follow Depth", NormalisableRange<float> (0.0f, 12.0f, 0.1f), 6.0f,
                                                  AudioParameterFloatAttributes().withLabel ("dB")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "sens", 1 }, "Follow Sensitivity", NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f,
                                                  AudioParameterFloatAttributes().withLabel ("%")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "lo", 1 }, "Follow Low", hz (200.0f, 10000.0f), 1500.0f,
                                                  AudioParameterFloatAttributes().withLabel ("Hz")));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "hi", 1 }, "Follow High", hz (1000.0f, 20000.0f), 16000.0f,
                                                  AudioParameterFloatAttributes().withLabel ("Hz")));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "autogain", 1 }, "Auto Gain", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "delta", 1 }, "Delta", false));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "flisten", 1 }, "Follow Listen", false));
    l.add (std::make_unique<AudioParameterFloat> (ParameterID { "out", 1 }, "Output", NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f,
                                                  AudioParameterFloatAttributes().withLabel ("dB")));
    return l;
}

SynthTameProcessor::SynthTameProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMS", createLayout())
{
    pAmount = apvts.getRawParameterValue ("amount");
    pSpeed = apvts.getRawParameterValue ("speed");
    pMs = apvts.getRawParameterValue ("ms");
    pFollow = apvts.getRawParameterValue ("follow");
    pDepth = apvts.getRawParameterValue ("depth");
    pSens = apvts.getRawParameterValue ("sens");
    pLo = apvts.getRawParameterValue ("lo");
    pHi = apvts.getRawParameterValue ("hi");
    pAutoGain = apvts.getRawParameterValue ("autogain");
    pDelta = apvts.getRawParameterValue ("delta");
    pFollowListen = apvts.getRawParameterValue ("flisten");
    pOut = apvts.getRawParameterValue ("out");
    for (auto& lane : enableCmd) for (auto& e : lane) e.store (-1);
    for (auto& lane : removeCmd) for (auto& r : lane) r.store (false);
    for (auto& v : noteBufs) v.reserve ((size_t) kMaxNotes);

    for (auto& an : analyzers) an.prepare (sr);
    for (auto& an : segAnalyzers) an.prepare (sr);
    for (auto& e : engines) e.prepare (sr);
    for (auto& f : follows) f.prepare (sr);
    worker.startThread (juce::Thread::Priority::low);
    startTimerHz (30);
}

SynthTameProcessor::~SynthTameProcessor()
{
    stopTimer();
    reaper.end();
    wholeCancel.store (true);
    wholeWorker.stopThread (4000);
    worker.stopThread (2000);
}

bool SynthTameProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void SynthTameProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    const bool rateChanged = std::abs (sampleRate - sr) > 1.0;
    sr = sampleRate;
    if (rateChanged)
    {
        worker.stopThread (2000);
        for (auto& an : analyzers) an.prepare (sr);
        for (auto& an : segAnalyzers) an.prepare (sr);
        fifo.reset();
        maskFifo.reset();
        worker.startThread (juce::Thread::Priority::low);
    }
    for (auto& e : engines) e.prepare (sr);
    for (auto& f : follows) f.prepare (sr);
    const int look = engines[0].latency();
    setLatencySamples (look);
    dryL.assign ((size_t) look, 0.0f);
    dryR.assign ((size_t) look, 0.0f);
    dryPos = 0;
    work.setSize (2, std::max (1, samplesPerBlock), false, false, true);
    outSmoothed = juce::Decibels::decibelsToGain (pOut->load());
    pPre = pPost = 1.0e-9; makeup = 1.0;
}

//==============================================================================
void SynthTameProcessor::startLearning (bool addToLearned)
{
    cancelWholeSong();
    setWholeMessage ({});
    lockCmd.store (addToLearned ? 1 : 2);
    learnMode.store (addToLearned ? modeAdd : modeFresh);
    learnResetRequest.store (true);
    learning.store (true);
}

void SynthTameProcessor::stopLearning()
{
    if (wholeState.load() == wholeArmed) { wholeState.store (wholeIdle); learnMode.store (modeNone); return; }
    learning.store (false);
    learnFinishRequest.store (true);
}

void SynthTameProcessor::clearBands()
{
    cancelWholeSong();
    setWholeMessage ({});
    learning.store (false);
    learnMode.store (modeNone);
    clearRequest.store (true);
    learnResetRequest.store (true);
}

void SynthTameProcessor::setBandEnabled (int lane, int index, bool on)
{
    if (lane >= 0 && lane < 2 && index >= 0 && index < st::Engine::kMaxBands) enableCmd[(size_t) lane][(size_t) index].store (on ? 1 : 0);
}

void SynthTameProcessor::removeBand (int lane, int index)
{
    if (lane >= 0 && lane < 2 && index >= 0 && index < st::Engine::kMaxBands) removeCmd[(size_t) lane][(size_t) index].store (true);
    if (listenLane.load() == lane && listenBand.load() == index) listenBand.store (-1);
}

UiSnapshot SynthTameProcessor::getSnapshot()
{
    const juce::SpinLock::ScopedLockType sl (snapLock);
    return snap;
}

//==============================================================================
// Learn whole song. In REAPER, on a track with audio items: read it and analyse it (no playback).
// MIDI tracks and other hosts: wait for play, then listen to the whole song.
void SynthTameProcessor::startWholeSong()
{
    if (learning.load()) stopLearning();
    cancelWholeSong();
    setWholeMessage ({});

    juce::String error;
    if (reaper.isReaper() && reaper.begin (sr, error))
    {
        wholeL.clear(); wholeR.clear();
        wholeL.reserve ((size_t) (sr * 60.0 * 6.0));
        wholeR.reserve ((size_t) (sr * 60.0 * 6.0));
        wholeMs = isMidSide();
        wholeProgress.store (0.0f);
        wholeCancel.store (false);
        wholeState.store (wholeReading);
        return;   // the timer reads it
    }
    if (reaper.isReaper())
        setWholeMessage ("Can't read this track (" + error + "). Press play and let the whole song run.");
    wholeState.store (wholeArmed);
    learnMode.store (modeWhole);
}

void SynthTameProcessor::cancelWholeSong()
{
    reaper.end();
    if (wholeWorker.isThreadRunning()) { wholeCancel.store (true); wholeWorker.stopThread (4000); }
    wholeCancel.store (false);
    const int state = wholeState.load();
    if (state != wholeIdle) wholeState.store (wholeIdle);
    if (state == wholeArmed) learnMode.store (modeNone);
}

void SynthTameProcessor::timerCallback()
{
    if (wholeState.load() == wholeReading)
    {
        const bool more = reaper.read (wholeL, wholeR, 20.0);   // ~20 s of audio per tick keeps REAPER responsive
        wholeProgress.store (0.25f * reaper.progress());
        if (! more)
        {
            reaper.end();
            wholeState.store (wholeAnalysing);
            wholeCancel.store (false);
            wholeWorker.startThread (juce::Thread::Priority::low);
        }
    }
    if (++noteRefreshTick >= 45) { noteRefreshTick = 0; refreshTimelineNotes(); }
}

void SynthTameProcessor::refreshTimelineNotes()
{
    if (! reaper.isReaper()) return;
    std::vector<ReaperBridge::Note> notes;
    if (! reaper.readNotes (notes, kMaxNotes)) return;
    const int inactive = 1 - noteActive.load();
    auto& dst = noteBufs[(size_t) inactive];
    dst.clear();
    dst.insert (dst.end(), notes.begin(), notes.end());   // capacity is reserved: no reallocation
    noteActive.store (inactive);
    timelineNoteCount.store ((int) notes.size());
}

void SynthTameProcessor::publishBands (int lane, const std::array<st::BandInfo, st::Engine::kMaxBands>& bands)
{
    {
        const juce::SpinLock::ScopedLockType sl (restoreLock);
        restoreBands[(size_t) lane] = bands;
        restoreLane[(size_t) lane] = true;
        restorePending.store (true);
    }
    const juce::SpinLock::ScopedLockType sl (snapLock);
    snap.bands[(size_t) lane] = bands;
}

//==============================================================================
void SynthTameProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numCh = std::min (2, getTotalNumInputChannels());
    const int n = buffer.getNumSamples();
    for (int c = numCh; c < getTotalNumOutputChannels(); ++c) buffer.clear (c, 0, n);
    if (numCh == 0 || n == 0) return;
    const bool ms = isMidSide() && numCh == 2;

    // ---- messages from the GUI / state / analysis
    if (clearRequest.exchange (false)) for (auto& e : engines) e.clearBands();

    bool playing = false;
    double playTime = 0;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto t = pos->getTimeInSeconds()) playTime = *t;
        }
    if (wholeState.load() == wholeArmed && playing)
    {
        wholeState.store (wholeIdle);
        for (auto& e : engines) e.clearBands();
        learnMode.store (modeWhole);
        learnResetRequest.store (true);
        learning.store (true);
    }
    else if (learnMode.load() == modeWhole && learning.load() && wasPlaying && ! playing)
    {
        learning.store (false);
        learnFinishRequest.store (true);
    }
    wasPlaying = playing;

    {
        const int lc = lockCmd.exchange (0);
        if (lc == 1) for (auto& e : engines) e.lockAll();
        else if (lc == 2) for (auto& e : engines) e.unlockAll();
    }
    if (restorePending.load())
    {
        const juce::SpinLock::ScopedTryLockType tl (restoreLock);
        if (tl.isLocked())
        {
            for (int lane = 0; lane < 2; ++lane)
            {
                if (! restoreLane[(size_t) lane]) continue;
                engines[(size_t) lane].clearBands();
                for (int i = 0; i < st::Engine::kMaxBands; ++i) engines[(size_t) lane].restoreBand (i, restoreBands[(size_t) lane][(size_t) i]);
                restoreLane[(size_t) lane] = false;
            }
            restorePending.store (false);
        }
    }
    const int v = resultVersion.load();
    if (v != appliedVersion)
    {
        const juce::SpinLock::ScopedTryLockType tl (resultLock);
        if (tl.isLocked())
        {
            for (int lane = 0; lane < 2; ++lane)
                if (pendingHas[(size_t) lane]) engines[(size_t) lane].applyAnalysis (pendingResult[(size_t) lane]);
            if (pendingLockAfter) for (auto& e : engines) e.lockAll();
            if (pendingFinal) { for (auto& e : engines) e.unlockAll(); learnMode.store (modeNone); }
            appliedVersion = v;
        }
    }
    for (int lane = 0; lane < 2; ++lane)
        for (int i = 0; i < st::Engine::kMaxBands; ++i)
        {
            const int cmd = enableCmd[(size_t) lane][(size_t) i].exchange (-1);
            if (cmd >= 0) engines[(size_t) lane].setBandEnabled (i, cmd == 1);
            if (removeCmd[(size_t) lane][(size_t) i].exchange (false)) engines[(size_t) lane].removeBand (i);
        }

    // ---- notes playing now: MIDI input, plus the MIDI items of this track (REAPER)
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (m.isNoteOn()) midiHeld.set (m.getNoteNumber());
        else if (m.isNoteOff()) midiHeld.clear (m.getNoteNumber());
        else if (m.isAllNotesOff() || m.isAllSoundOff()) midiHeld = {};
    }
    st::NoteMask notes = midiHeld;
    if (playing)
    {
        const auto& nv = noteBufs[(size_t) noteActive.load()];
        for (const auto& nt : nv)
        {
            if (nt.start > playTime) break;
            if (nt.end > playTime) notes.set (nt.pitch);
        }
    }
    int held = 0;
    for (int k = 0; k < 128; ++k) if (notes.has (k)) ++held;
    for (auto& e : engines) e.setNotes (notes);

    // ---- settings
    const int listenL = listenLane.load(), listenB = listenBand.load();
    const int sp = (int) pSpeed->load();
    for (int lane = 0; lane < 2; ++lane)
    {
        st::Settings s;
        s.amount = pAmount->load() * 0.01f;
        s.speed = sp == 0 ? 2.0f : (sp == 2 ? 0.5f : 1.0f);
        s.learning = learning.load();
        s.listenBand = (listenB >= 0 && listenL == lane) ? listenB : -1;
        engines[(size_t) lane].setSettings (s);
    }
    st::Follow::Params fp;
    fp.on = pFollow->load() > 0.5f;
    fp.depth = pDepth->load();
    fp.sensitivity = pSens->load() * 0.01f;
    fp.loHz = pLo->load();
    fp.hiHz = std::max (pHi->load(), fp.loHz * 1.5f);
    fp.speed = sp == 0 ? 2.0f : (sp == 2 ? 0.5f : 1.0f);
    for (auto& f : follows) f.setParams (fp);

    float* io[2] = { buffer.getWritePointer (0), numCh > 1 ? buffer.getWritePointer (1) : buffer.getWritePointer (0) };

    // ---- feed the analysis (raw input) and the spectrum display
    if (learning.load())
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (n, s1, n1, s2, n2);
        if (n1 > 0) { std::copy (io[0], io[0] + n1, fifoL.begin() + s1); std::copy (io[1], io[1] + n1, fifoR.begin() + s1); }
        if (n2 > 0) { std::copy (io[0] + n1, io[0] + n1 + n2, fifoL.begin() + s2); std::copy (io[1] + n1, io[1] + n1 + n2, fifoR.begin() + s2); }
        fifo.finishedWrite (n1 + n2);
        int m1, k1, m2, k2;
        maskFifo.prepareToWrite (1, m1, k1, m2, k2);
        if (k1 + k2 > 0) { maskBuf[(size_t) (k1 > 0 ? m1 : m2)] = { n1 + n2, notes, ms }; maskFifo.finishedWrite (1); }
    }
    {
        int sp2 = scopePos.load();
        for (int i = 0; i < n; ++i) { scope[(size_t) sp2] = 0.5f * (io[0][i] + io[1][i]); sp2 = (sp2 + 1) & (kScopeSize - 1); }
        scopePos.store (sp2);
    }

    // ---- delayed dry copy (for DELTA and auto gain)
    if (work.getNumSamples() < n) work.setSize (2, n, false, false, true);
    float* dry[2] = { work.getWritePointer (0), work.getWritePointer (1) };
    const int look = (int) dryL.size();
    for (int i = 0; i < n; ++i)
    {
        dry[0][i] = dryL[(size_t) dryPos]; dry[1][i] = dryR[(size_t) dryPos];
        dryL[(size_t) dryPos] = io[0][i]; dryR[(size_t) dryPos] = io[1][i];
        dryPos = (dryPos + 1) % std::max (1, look);
    }

    // ---- correct
    const bool bandListen = listenB >= 0;
    const bool followListen = pFollowListen->load() > 0.5f && ! bandListen;
    if (ms)
    {
        for (int i = 0; i < n; ++i)
        {
            const float l = io[0][i], r = io[1][i];
            io[0][i] = 0.5f * (l + r);
            io[1][i] = 0.5f * (l - r);
        }
        float* mid[1] = { io[0] };
        float* side[1] = { io[1] };
        engines[0].process (mid, 1, n);
        engines[1].process (side, 1, n);
        if (bandListen)
        {
            juce::FloatVectorOperations::clear (listenL == 0 ? io[1] : io[0], n);
        }
        else
        {
            follows[0].process (mid, 1, n, followListen);
            follows[1].process (side, 1, n, followListen);
        }
        for (int i = 0; i < n; ++i)
        {
            const float m = io[0][i], s = io[1][i];
            io[0][i] = m + s;
            io[1][i] = m - s;
        }
    }
    else
    {
        engines[0].process (io, numCh, n);
        if (! bandListen) follows[0].process (io, numCh, n, followListen);
    }

    // ---- delta, auto gain, output
    const bool delta = pDelta->load() > 0.5f && ! bandListen && ! followListen;
    const bool autoGain = pAutoGain->load() > 0.5f && ! bandListen && ! followListen && ! delta;
    const double agA = 1.0 - std::exp (-1.0 / (2.0 * sr));
    const double mkA = 1.0 - std::exp (-1.0 / (0.4 * sr));
    const float outTarget = juce::Decibels::decibelsToGain (pOut->load());
    const float oa = 1.0f - std::exp (-1.0f / (0.02f * (float) sr));
    for (int i = 0; i < n; ++i)
    {
        double pre = 0, post = 0;
        for (int c = 0; c < numCh; ++c) { pre += (double) dry[c][i] * dry[c][i]; post += (double) io[c][i] * io[c][i]; }
        if (pre > 1.0e-9) { pPre += agA * (pre - pPre); pPost += agA * (post - pPost); }
        const double mkT = std::clamp (std::sqrt (pPre / std::max (pPost, 1.0e-12)), 1.0, 2.0);
        makeup += mkA * (mkT - makeup);
        outSmoothed += oa * (outTarget - outSmoothed);
        for (int c = 0; c < numCh; ++c)
        {
            float y = io[c][i];
            if (delta) y = y - dry[c][i];
            else if (autoGain) y = (float) (y * makeup);
            io[c][i] = y * outSmoothed;
        }
    }

    // ---- publish for the GUI (about 40 times a second)
    snapCounter += n;
    if (snapCounter >= (int) (sr / 40.0))
    {
        const juce::SpinLock::ScopedTryLockType tl (snapLock);
        if (tl.isLocked())
        {
            snapCounter = 0;
            for (int lane = 0; lane < 2; ++lane)
            {
                for (int i = 0; i < st::Engine::kMaxBands; ++i) snap.bands[(size_t) lane][(size_t) i] = engines[(size_t) lane].info (i);
                for (int b = 0; b < st::Follow::kBands; ++b) snap.follow[(size_t) lane][(size_t) b] = follows[(size_t) lane].bandCut (b);
            }
            snap.followBands = follows[0].numBands();
            snap.makeupDb = autoGain ? (float) (20.0 * std::log10 (makeup)) : 0.0f;
            snap.midSide = ms;
            snap.heldNotes = held;
        }
    }
}

//==============================================================================
juce::ValueTree SynthTameProcessor::bandsToTree()
{
    const auto sn = getSnapshot();
    juce::ValueTree t ("BANDS");
    for (int lane = 0; lane < 2; ++lane)
        for (int i = 0; i < st::Engine::kMaxBands; ++i)
        {
            const auto& b = sn.bands[(size_t) lane][(size_t) i];
            if (! b.active) continue;
            juce::ValueTree c ("BAND");
            c.setProperty ("lane", lane, nullptr);
            c.setProperty ("slot", i, nullptr);
            c.setProperty ("enabled", b.enabled, nullptr);
            c.setProperty ("type", b.spec.type, nullptr);
            c.setProperty ("kind", b.spec.kind, nullptr);
            c.setProperty ("freq", b.spec.freq, nullptr);
            c.setProperty ("q", b.spec.q, nullptr);
            c.setProperty ("maxCut", b.spec.maxCut, nullptr);
            c.setProperty ("residual", b.spec.residual, nullptr);
            c.setProperty ("note1", b.spec.note1, nullptr);
            c.setProperty ("note2", b.spec.note2, nullptr);
            c.setProperty ("harmonic", b.spec.harmonic, nullptr);
            c.setProperty ("threshold", b.threshold, nullptr);
            c.setProperty ("ticks", (juce::int64) b.learnTicks, nullptr);
            t.appendChild (c, nullptr);
        }
    return t;
}

void SynthTameProcessor::bandsFromTree (const juce::ValueTree& t)
{
    if (! t.hasType ("BANDS")) return;
    std::array<std::array<st::BandInfo, st::Engine::kMaxBands>, 2> bands {};
    for (const auto& c : t)
    {
        const int lane = c.getProperty ("lane", 0), i = c.getProperty ("slot", -1);
        if (lane < 0 || lane > 1 || i < 0 || i >= st::Engine::kMaxBands) continue;
        auto& b = bands[(size_t) lane][(size_t) i];
        b.active = true;
        b.enabled = c.getProperty ("enabled", true);
        b.spec.type = c.getProperty ("type", 0);
        b.spec.kind = c.getProperty ("kind", 1);
        b.spec.freq = c.getProperty ("freq", 1000.0f);
        b.spec.q = c.getProperty ("q", 4.0f);
        b.spec.maxCut = c.getProperty ("maxCut", 6.0f);
        b.spec.residual = c.getProperty ("residual", 4.0f);
        b.spec.note1 = c.getProperty ("note1", -1);
        b.spec.note2 = c.getProperty ("note2", -1);
        b.spec.harmonic = c.getProperty ("harmonic", 0);
        b.threshold = c.getProperty ("threshold", 0.0f);
        b.learnTicks = (long) (juce::int64) c.getProperty ("ticks", (juce::int64) 0);
    }
    for (int lane = 0; lane < 2; ++lane) publishBands (lane, bands[(size_t) lane]);
}

//==============================================================================
juce::AudioProcessorEditor* SynthTameProcessor::createEditor()
{
    return new SynthTameEditor (*this);
}

void SynthTameProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    state.setProperty ("editorW", editorWidth.load(), nullptr);
    state.setProperty ("editorH", editorHeight.load(), nullptr);
    state.removeChild (state.getChildWithName ("BANDS"), nullptr);
    state.appendChild (bandsToTree(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void SynthTameProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.hasType (apvts.state.getType()))
        {
            editorWidth.store ((int) tree.getProperty ("editorW", editorWidth.load()));
            editorHeight.store ((int) tree.getProperty ("editorH", editorHeight.load()));
            const auto bands = tree.getChildWithName ("BANDS").createCopy();
            tree.removeChild (tree.getChildWithName ("BANDS"), nullptr);
            apvts.replaceState (tree);
            if (bands.isValid()) bandsFromTree (bands);
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new SynthTameProcessor();
}
