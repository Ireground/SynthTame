#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "Engine.h"
#include "WholeSong.h"
#include "ReaperBridge.h"

class SynthTameProcessor;

//==============================================================================
// Runs the analysis on a background thread while learning.
class AnalysisThread : public juce::Thread
{
public:
    explicit AnalysisThread (SynthTameProcessor& p) : juce::Thread ("SynthTame analysis"), proc (p) {}
    void run() override;
private:
    SynthTameProcessor& proc;
};

// Learn whole song from audio read off the track, off the audio thread.
class WholeSongThread : public juce::Thread
{
public:
    explicit WholeSongThread (SynthTameProcessor& p) : juce::Thread ("SynthTame whole song"), proc (p) {}
    void run() override;
private:
    SynthTameProcessor& proc;
};

//==============================================================================
struct UiSnapshot
{
    std::array<std::array<st::BandInfo, st::Engine::kMaxBands>, 2> bands {};   // [lane]: stereo/mid, side
    std::array<std::array<float, st::Follow::kBands>, 2> follow {};
    int followBands = 0;
    float makeupDb = 0.0f;
    bool midSide = false;
    int heldNotes = 0;
};

class SynthTameProcessor : public juce::AudioProcessor,
                           public juce::VST3ClientExtensions,
                           private juce::Timer
{
public:
    SynthTameProcessor();
    ~SynthTameProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "SynthTame"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.05; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::VST3ClientExtensions* getVST3ClientExtensions() override { return this; }
    void setIHostApplication (Steinberg::FUnknown* h) override { reaper.setHostContext (h); }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    juce::AudioProcessorValueTreeState apvts;

    //==========================================================================
    // GUI side
    enum LearnMode { modeNone = 0, modeFresh = 1, modeAdd = 2, modeWhole = 3 };
    enum WholeState { wholeIdle = 0, wholeReading = 1, wholeAnalysing = 2, wholeArmed = 3 };
    void startLearning (bool addToLearned = false);
    void stopLearning();
    bool isLearning() const { return learning.load(); }
    void startWholeSong();
    void cancelWholeSong();
    void clearBands();
    int  getLearnMode() const { return learnMode.load(); }
    int  getWholeState() const { return wholeState.load(); }
    float getWholeProgress() const { return wholeProgress.load(); }
    juce::String getWholeMessage() const { const juce::SpinLock::ScopedLockType sl (msgLock); return wholeMessage; }
    bool hasTimelineNotes() const { return timelineNoteCount.load() > 0; }

    void setBandEnabled (int lane, int index, bool on);
    void removeBand (int lane, int index);
    void setListen (int lane, int index) { listenLane.store (lane); listenBand.store (index); }
    int  getListenLane() const { return listenLane.load(); }
    int  getListenBand() const { return listenBand.load(); }
    bool isMidSide() const { return pMs->load() > 0.5f; }

    UiSnapshot getSnapshot();
    float learnedSeconds() const { return voicedSeconds.load(); }

    juce::ValueTree bandsToTree();
    void bandsFromTree (const juce::ValueTree& t);

    static constexpr int kScopeSize = 4096;
    std::array<float, kScopeSize> scope {};
    std::atomic<int> scopePos { 0 };
    double getSampleRateSafe() const { return sr; }

    std::atomic<int> editorWidth { 980 }, editorHeight { 640 };

private:
    friend class AnalysisThread;
    friend class WholeSongThread;
    void timerCallback() override;
    void setWholeMessage (const juce::String& m) { const juce::SpinLock::ScopedLockType sl (msgLock); wholeMessage = m; }
    void publishBands (int lane, const std::array<st::BandInfo, st::Engine::kMaxBands>& bands);
    void refreshTimelineNotes();

    double sr = 48000;
    std::array<st::Engine, 2> engines;
    std::array<st::Follow, 2> follows;
    std::array<st::Analyzer, 2> analyzers, segAnalyzers;
    AnalysisThread worker { *this };
    WholeSongThread wholeWorker { *this };
    ReaperBridge reaper;

    // whole song (message thread reads, worker analyses)
    std::vector<float> wholeL, wholeR;
    bool wholeMs = false;
    std::atomic<bool> wholeCancel { false };
    std::atomic<float> wholeProgress { 0.0f };
    std::atomic<int> wholeState { wholeIdle };
    mutable juce::SpinLock msgLock;
    juce::String wholeMessage;
    bool wasPlaying = false;

    // audio -> analysis: L/R samples, plus the notes held during each block
    static constexpr int kFifo = 1 << 18;
    juce::AbstractFifo fifo { kFifo };
    std::vector<float> fifoL = std::vector<float> ((size_t) kFifo, 0.0f), fifoR = std::vector<float> ((size_t) kFifo, 0.0f);
    struct MaskEntry { int n = 0; st::NoteMask m; bool ms = false; };
    juce::AbstractFifo maskFifo { 4096 };
    std::vector<MaskEntry> maskBuf = std::vector<MaskEntry> (4096);

    // analysis -> audio
    juce::SpinLock resultLock;
    std::array<st::AnalysisResult, 2> pendingResult;
    std::array<bool, 2> pendingHas { false, false };
    bool pendingLockAfter = false, pendingFinal = false;
    std::atomic<int> resultVersion { 0 };
    int appliedVersion = 0;

    // restore / whole song -> audio
    juce::SpinLock restoreLock;
    std::array<std::array<st::BandInfo, st::Engine::kMaxBands>, 2> restoreBands {};
    std::array<bool, 2> restoreLane { false, false };
    std::atomic<bool> restorePending { false };

    // MIDI notes from the timeline (REAPER): double buffer, swapped by index
    static constexpr int kMaxNotes = 20000;
    std::array<std::vector<ReaperBridge::Note>, 2> noteBufs;
    std::atomic<int> noteActive { 0 };
    std::atomic<int> timelineNoteCount { 0 };
    int noteRefreshTick = 0;
    st::NoteMask midiHeld;

    // audio -> GUI
    juce::SpinLock snapLock;
    UiSnapshot snap;
    int snapCounter = 0;

    std::atomic<bool> learning { false }, learnResetRequest { false }, learnFinishRequest { false };
    std::atomic<bool> clearRequest { false };
    std::atomic<int> learnMode { modeNone }, lockCmd { 0 };
    std::atomic<float> voicedSeconds { 0.0f };
    std::array<std::array<std::atomic<int>, st::Engine::kMaxBands>, 2> enableCmd;
    std::array<std::array<std::atomic<bool>, st::Engine::kMaxBands>, 2> removeCmd;
    std::atomic<int> listenLane { 0 }, listenBand { -1 };

    std::atomic<float>* pAmount, *pSpeed, *pMs, *pFollow, *pDepth, *pSens, *pLo, *pHi, *pAutoGain, *pDelta, *pFollowListen, *pOut;
    float outSmoothed = 1.0f;
    double pPre = 1.0e-9, pPost = 1.0e-9, makeup = 1.0;
    std::vector<float> dryL, dryR;   // delayed input for DELTA
    int dryPos = 0;
    juce::AudioBuffer<float> work;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthTameProcessor)
};
