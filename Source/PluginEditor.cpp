#include "PluginEditor.h"

using namespace stui;

static constexpr double kMinHz = 40.0, kMaxHz = 18000.0;
static constexpr double kTopDb = 4.0, kBottomDb = -16.0;

static juce::String noteName (int midi)
{
    if (midi < 0) return {};
    return juce::String (st::pcName (midi)) + juce::String (midi / 12 - 1);
}

static juce::String hzText (double hz)
{
    if (hz >= 1000.0) return juce::String (hz / 1000.0, hz >= 10000.0 ? 1 : (std::fmod (hz, 1000.0) < 1.0 ? 0 : 1)) + " kHz";
    return juce::String ((int) std::lround (hz)) + " Hz";
}

static juce::String ordinal (int n)
{
    if (n == 2) return "2nd";
    if (n == 3) return "3rd";
    return juce::String (n) + "th";
}

juce::Colour stui::bandColour (int kind)
{
    switch (kind)
    {
        case st::BandSpec::noteRing: return cNote;
        case st::BandSpec::peak:     return cPeak;
        case st::BandSpec::harsh:    return cHarsh;
        case st::BandSpec::fizz:     return cFizz;
        default:                     return cMud;
    }
}

juce::String stui::bandName (const st::BandSpec& b)
{
    switch (b.kind)
    {
        case st::BandSpec::noteRing:
        {
            juce::String n = noteName (b.note1);
            if (b.note2 >= 0) n << ", " << noteName (b.note2);
            return n.isEmpty() ? "Rings on notes" : "Rings on " + n;
        }
        case st::BandSpec::peak:  return b.freq >= 1500.0f ? "Whistle" : "Resonance";
        case st::BandSpec::harsh: return "Harshness";
        case st::BandSpec::fizz:  return "Fizz";
        default:                  return "Mud";
    }
}

juce::String stui::bandDetail (const st::BandSpec& b)
{
    switch (b.kind)
    {
        case st::BandSpec::noteRing: return hzText (b.freq) + "  ·  " + ordinal (b.harmonic) + " harmonic, only while those notes play";
        case st::BandSpec::peak:     return hzText (b.freq) + "  ·  fixed, cut when it sticks out";
        case st::BandSpec::harsh:    return hzText (b.freq) + "  ·  2-5 kHz bite";
        case st::BandSpec::fizz:     return "above " + hzText (b.freq) + "  ·  supersaw fizz";
        default:                     return hzText (b.freq) + "  ·  low-mid build-up";
    }
}

void stui::showRemoveMenu (SynthTameProcessor& proc, int lane, int slot, const st::BandSpec& spec, juce::Component* target)
{
    juce::PopupMenu m;
    m.addSectionHeader (bandName (spec));
    m.addItem (1, "Remove this correction");
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target).withMousePosition(),
                     [&proc, lane, slot] (int r) { if (r == 1) proc.removeBand (lane, slot); });
}

//==============================================================================
LookAndFeel::LookAndFeel()
{
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, accent.withAlpha (0.4f));
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::backgroundColourId, panel);
    setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.4f));
    setColour (juce::CaretComponent::caretColourId, accent);
    setColour (juce::TooltipWindow::backgroundColourId, panel.brighter (0.1f));
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, panelEdge);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::headerTextColourId, textDim);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.35f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
}

void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                    float start, float end, juce::Slider& s)
{
    auto b = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f * scale);
    const float size = std::min (b.getWidth(), b.getHeight());
    b = b.withSizeKeepingCentre (size, size);
    const auto c = b.getCentre();
    const float r = size * 0.5f;
    const float thick = std::max (2.5f, r * 0.13f);
    const auto col = s.findColour (juce::Slider::rotarySliderFillColourId);

    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff1d3150), c.x, c.y - r,
                                             juce::Colour (0xff0e1828), c.x, c.y + r, false));
    g.fillEllipse (b.reduced (thick * 1.6f));
    g.setColour (panelEdge);
    g.drawEllipse (b.reduced (thick * 1.6f), 1.0f);

    juce::Path trk;
    trk.addCentredArc (c.x, c.y, r - thick * 0.5f, r - thick * 0.5f, 0, start, end, true);
    g.setColour (grid.brighter (0.15f));
    g.strokePath (trk, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const bool bipolar = s.getMinimum() < 0 && s.getMaximum() > 0;
    const float zeroAng = bipolar ? start + (end - start) * (float) s.valueToProportionOfLength (0.0) : start;
    const float ang = start + pos * (end - start);
    juce::Path val;
    val.addCentredArc (c.x, c.y, r - thick * 0.5f, r - thick * 0.5f, 0, std::min (zeroAng, ang), std::max (zeroAng, ang), true);
    g.setColour (col.withAlpha (s.isEnabled() ? 1.0f : 0.4f));
    g.strokePath (val, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float pr = r - thick * 2.4f;
    juce::Point<float> p1 (c.x + pr * 0.35f * std::sin (ang), c.y - pr * 0.35f * std::cos (ang));
    juce::Point<float> p2 (c.x + pr * std::sin (ang), c.y - pr * std::cos (ang));
    g.setColour (text);
    g.drawLine ({ p1, p2 }, std::max (2.0f, thick * 0.6f));
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    const auto col = b.findColour (juce::TextButton::buttonOnColourId);
    g.setColour (on ? col.withAlpha (0.22f) : panel.brighter (over ? 0.15f : 0.0f));
    g.fillRoundedRectangle (r, std::min (8.0f * scale, r.getHeight() * 0.3f));
    g.setColour (on ? col : panelEdge.brighter (over ? 0.3f : 0.0f));
    g.drawRoundedRectangle (r, std::min (8.0f * scale, r.getHeight() * 0.3f), 1.2f);
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool over, bool)
{
    const bool on = b.getToggleState();
    g.setColour (on ? b.findColour (juce::TextButton::buttonOnColourId).brighter (0.3f) : (over ? text : textDim));
    g.setFont (juce::FontOptions (std::min (b.getHeight() * 0.42f, 13.0f * scale), juce::Font::bold));
    g.drawText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred);
}

juce::Label* LookAndFeel::createSliderTextBox (juce::Slider& s)
{
    auto* l = LookAndFeel_V4::createSliderTextBox (s);
    l->setColour (juce::Label::textColourId, text);
    l->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    l->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
    l->setFont (juce::FontOptions (12.5f * scale));
    return l;
}

//==============================================================================
SpectrumDisplay::SpectrumDisplay (SynthTameProcessor& p) : proc (p)
{
    fftData.assign (4096, 0.0f);
    window.resize (2048);
    for (int i = 0; i < 2048; ++i) window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / 2047.0f);
    smoothDb.assign (1025, -120.0f);
}

juce::Rectangle<float> SpectrumDisplay::plotArea() const
{
    return getLocalBounds().toFloat().reduced (10.0f * scale, 8.0f * scale).withTrimmedBottom (14.0f * scale).withTrimmedLeft (22.0f * scale);
}
float SpectrumDisplay::xForHz (double hz) const
{
    auto a = plotArea();
    return a.getX() + a.getWidth() * (float) (std::log (hz / kMinHz) / std::log (kMaxHz / kMinHz));
}
float SpectrumDisplay::yForDb (double db) const
{
    auto a = plotArea();
    return a.getY() + a.getHeight() * (float) ((kTopDb - db) / (kTopDb - kBottomDb));
}

double SpectrumDisplay::bandsDb (double hz, bool atMax) const
{
    using C = std::complex<double>;
    C h (1.0, 0.0);
    for (const auto& b : snap.bands[(size_t) lane])
    {
        if (! b.active || ! b.enabled) continue;
        const double cut = atMax ? std::min (15.0, (double) b.spec.maxCut * amount) : (double) b.cutDb;
        const double G = std::pow (10.0, -cut / 20.0);
        const C s (0.0, hz / b.spec.freq);
        if (b.spec.type == st::BandSpec::highShelf)
        {
            const double k = 1.41421356;
            h *= (G * s * s + std::sqrt (G) * k * s + 1.0) / (s * s + k * s + 1.0);
        }
        else
        {
            const double k = 1.0 / b.spec.q;
            h *= (s * s + G * k * s + 1.0) / (s * s + k * s + 1.0);
        }
    }
    return 20.0 * std::log10 (std::abs (h) + 1.0e-9);
}

double SpectrumDisplay::followDb (double hz) const
{
    using C = std::complex<double>;
    C h (1.0, 0.0);
    for (int b = 0; b < snap.followBands; ++b)
    {
        const double cut = snap.follow[(size_t) lane][(size_t) b];
        if (cut < 0.01) continue;
        const double G = std::pow (10.0, -cut / 20.0);
        const C s (0.0, hz / st::Follow::bandHz (b));
        const double k = 1.0 / 4.0;
        h *= (s * s + G * k * s + 1.0) / (s * s + k * s + 1.0);
    }
    return 20.0 * std::log10 (std::abs (h) + 1.0e-9);
}

void SpectrumDisplay::update (const UiSnapshot& s, float amt, int viewLane, float lo, float hi)
{
    snap = s;
    amount = amt;
    lane = viewLane;
    loHz = lo; hiHz = hi;

    const int pos = proc.scopePos.load();
    for (int i = 0; i < 2048; ++i)
    {
        const int idx = (pos - 2048 + i + SynthTameProcessor::kScopeSize) & (SynthTameProcessor::kScopeSize - 1);
        fftData[(size_t) i] = proc.scope[(size_t) idx] * window[(size_t) i];
    }
    std::fill (fftData.begin() + 2048, fftData.end(), 0.0f);
    fft.performFrequencyOnlyForwardTransform (fftData.data());
    for (int k = 0; k <= 1024; ++k)
    {
        const float db = juce::Decibels::gainToDecibels (fftData[(size_t) k] * 2.0f / 1024.0f, -120.0f);
        auto& sm = smoothDb[(size_t) k];
        sm = db > sm ? sm + 0.5f * (db - sm) : sm + 0.12f * (db - sm);
    }
    repaint();
}

void SpectrumDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isPopupMenu()) return;
    int best = -1; float bestD = 12.0f * scale;
    for (int i = 0; i < st::Engine::kMaxBands; ++i)
    {
        const auto& b = snap.bands[(size_t) lane][(size_t) i];
        if (! b.active) continue;
        const float x = xForHz (b.spec.freq), y = yForDb (-b.cutDb);
        const float d = e.position.getDistanceFrom ({ x, y });
        const float dx = std::abs (e.position.x - x);
        const float dd = std::min (d, (e.position.y >= yForDb (0) - 4 * scale && e.position.y <= y + 4 * scale) ? dx : d);
        if (dd < bestD) { bestD = dd; best = i; }
    }
    if (best >= 0) showRemoveMenu (proc, lane, best, snap.bands[(size_t) lane][(size_t) best].spec, this);
}

void SpectrumDisplay::paint (juce::Graphics& g)
{
    const float s = scale;
    auto bounds = getLocalBounds().toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, 8.0f * s);
    g.setColour (panelEdge);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f * s, 1.0f);

    const auto a = plotArea();
    g.setFont (juce::FontOptions (10.0f * s));
    for (double f : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        const float x = xForHz (f);
        g.setColour (grid);
        g.drawVerticalLine ((int) x, a.getY(), a.getBottom());
        g.setColour (textDim.withAlpha (0.8f));
        g.drawText (f >= 1000 ? juce::String ((int) (f / 1000)) + "k" : juce::String ((int) f),
                    juce::Rectangle<float> (x - 20 * s, a.getBottom() + 1 * s, 40 * s, 12 * s), juce::Justification::centred);
    }
    for (double db = 0; db >= kBottomDb; db -= 4.0)
    {
        const float y = yForDb (db);
        g.setColour (db == 0 ? panelEdge.brighter (0.25f) : grid);
        g.drawHorizontalLine ((int) y, a.getX(), a.getRight());
        g.setColour (textDim.withAlpha (0.8f));
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (a.getX() - 22 * s, y - 6 * s, 19 * s, 12 * s), juce::Justification::centredRight);
    }

    // Follow range, shaded
    {
        const float x0 = juce::jlimit (a.getX(), a.getRight(), xForHz (loHz)), x1 = juce::jlimit (a.getX(), a.getRight(), xForHz (hiHz));
        g.setColour (cFollow.withAlpha (0.05f));
        g.fillRect (juce::Rectangle<float> (x0, a.getY(), x1 - x0, a.getHeight()));
    }

    // input spectrum, faint
    {
        const double sr = proc.getSampleRateSafe();
        juce::Path sp;
        bool started = false;
        float lastX = -1;
        for (int k = 1; k <= 1024; ++k)
        {
            const double hz = k * sr / 2048.0;
            if (hz < kMinHz || hz > kMaxHz) continue;
            const float x = xForHz (hz);
            if (x - lastX < 1.5f && k > 1) continue;
            lastX = x;
            const float db = juce::jlimit (-84.0f, 0.0f, smoothDb[(size_t) k] + 4.5f * (float) std::log2 (hz / 1000.0));
            const float y = a.getBottom() - a.getHeight() * (db + 84.0f) / 84.0f;
            if (! started) { sp.startNewSubPath (x, a.getBottom()); started = true; }
            sp.lineTo (x, y);
        }
        if (started)
        {
            sp.lineTo (lastX, a.getBottom());
            sp.closeSubPath();
            g.setColour (accent.withAlpha (0.10f));
            g.fillPath (sp);
            g.setColour (accent.withAlpha (0.25f));
            g.strokePath (sp, juce::PathStrokeType (1.0f));
        }
    }

    // learned bands: what they can do at most (dashed) and what they do now (white);
    // Follow's live cuts (pink)
    for (int pass = 0; pass < 3; ++pass)
    {
        juce::Path p;
        for (float x = a.getX(); x <= a.getRight(); x += 2.0f)
        {
            const double hz = kMinHz * std::pow (kMaxHz / kMinHz, (double) ((x - a.getX()) / a.getWidth()));
            const double db = pass == 2 ? followDb (hz) : bandsDb (hz, pass == 0);
            const float y = juce::jlimit (a.getY(), a.getBottom(), yForDb (db));
            if (x == a.getX()) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        if (pass == 0)
        {
            g.setColour (textDim.withAlpha (0.45f));
            const float dashes[] = { 4.0f * s, 4.0f * s };
            juce::Path dashed;
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, p, dashes, 2);
            g.fillPath (dashed);
        }
        else
        {
            const auto col = pass == 2 ? cFollow : text;
            juce::Path fill (p);
            fill.lineTo (a.getRight(), yForDb (0)); fill.lineTo (a.getX(), yForDb (0)); fill.closeSubPath();
            g.setColour ((pass == 2 ? cFollow : cNote).withAlpha (0.12f));
            g.fillPath (fill);
            g.setColour (col.withAlpha (pass == 2 ? 0.9f : 1.0f));
            g.strokePath (p, juce::PathStrokeType ((pass == 2 ? 1.6f : 2.0f) * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    for (const auto& b : snap.bands[(size_t) lane])
    {
        if (! b.active) continue;
        const auto col = bandColour (b.spec.kind).withAlpha (b.enabled ? 1.0f : 0.35f);
        const float x = xForHz (b.spec.freq);
        const float y = yForDb (-b.cutDb);
        g.setColour (col.withAlpha (b.enabled ? 0.5f : 0.2f));
        g.drawLine (x, yForDb (0), x, y, 1.5f);
        g.setColour (col);
        g.fillEllipse (x - 5 * s, y - 5 * s, 10 * s, 10 * s);
        g.setColour (bgBottom);
        g.drawEllipse (x - 5 * s, y - 5 * s, 10 * s, 10 * s, 1.2f);
    }

    // legend
    auto lg = a.reduced (6 * s).removeFromTop (14 * s);
    g.setFont (juce::FontOptions (10.5f * s, juce::Font::bold));
    g.setColour (cFollow);
    g.drawText ("FOLLOW", lg, juce::Justification::topRight);
    g.setColour (text);
    g.drawText ("LEARNED", lg.withTrimmedRight (60 * s), juce::Justification::topRight);
    if (snap.midSide)
    {
        g.setColour (accent);
        g.drawText (lane == 0 ? "MID" : "SIDE", lg, juce::Justification::topLeft);
    }
    if (snap.heldNotes > 0)
    {
        g.setColour (cNote.withAlpha (0.9f));
        g.drawText (juce::String (snap.heldNotes) + (snap.heldNotes == 1 ? " NOTE" : " NOTES"), lg.withTrimmedLeft (snap.midSide ? 44 * s : 0), juce::Justification::topLeft);
    }
}

//==============================================================================
void BandList::update (const UiSnapshot& s, float amt)
{
    snap = s;
    amount = amt;
    if (! snap.midSide) lane = 0;
    rows.clear();
    const auto& bands = snap.bands[(size_t) viewLane()];
    for (int i = 0; i < st::Engine::kMaxBands; ++i) if (bands[(size_t) i].active) rows.push_back (i);
    std::sort (rows.begin(), rows.end(), [&bands] (int a, int b)
    {
        const auto fa = bands[(size_t) a].spec.type == st::BandSpec::highShelf ? 30000.0f : bands[(size_t) a].spec.freq;
        const auto fb = bands[(size_t) b].spec.type == st::BandSpec::highShelf ? 30000.0f : bands[(size_t) b].spec.freq;
        return fa < fb;
    });
    repaint();
}

juce::Rectangle<float> BandList::tabArea (int t) const
{
    auto head = getLocalBounds().toFloat().reduced (12.0f * scale, 6.0f * scale).removeFromTop (20.0f * scale);
    const float w = 52.0f * scale;
    return { head.getX() + 110.0f * scale + t * (w + 4.0f * scale), head.getY(), w, head.getHeight() };
}

juce::Rectangle<float> BandList::listArea() const
{
    auto a = getLocalBounds().toFloat().reduced (8.0f * scale);
    a.removeFromTop (24.0f * scale);
    return a;
}

float BandList::rowHeight() const
{
    const float fit = listArea().getHeight() / (float) std::max<size_t> (1, rows.size());
    return juce::jlimit (26.0f * scale, 40.0f * scale, fit);
}

juce::Rectangle<float> BandList::rowBounds (int r) const
{
    auto a = listArea();
    return { a.getX(), a.getY() + r * rowHeight(), a.getWidth(), rowHeight() - 4.0f * scale };
}
juce::Rectangle<float> BandList::switchArea (juce::Rectangle<float> row) const { return row.withWidth (40.0f * scale); }
juce::Rectangle<float> BandList::listenArea (juce::Rectangle<float> row) const { return row.withTrimmedLeft (row.getWidth() - 34.0f * scale); }

int BandList::partAt (juce::Point<float> p, int& row) const
{
    row = -1;
    if (snap.midSide)
        for (int t = 0; t < 2; ++t)
            if (tabArea (t).contains (p)) return 10 + t;
    for (int r = 0; r < (int) rows.size(); ++r)
    {
        const auto rb = rowBounds (r);
        if (! rb.contains (p)) continue;
        row = r;
        if (switchArea (rb).contains (p)) return 1;
        if (listenArea (rb).contains (p)) return 2;
        return 0;
    }
    return 0;
}

void BandList::mouseMove (const juce::MouseEvent& e)
{
    int r; const int part = partAt (e.position, r);
    if (r != hoverRow || part != hoverPart) { hoverRow = r; hoverPart = part; repaint(); }
    setMouseCursor (part > 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void BandList::mouseDown (const juce::MouseEvent& e)
{
    int r; const int part = partAt (e.position, r);
    if (part >= 10) { lane = part - 10; proc.setListen (lane, -1); update (snap, amount); return; }
    const int vl = viewLane();
    if (r >= 0 && e.mods.isPopupMenu())
    {
        showRemoveMenu (proc, vl, rows[(size_t) r], snap.bands[(size_t) vl][(size_t) rows[(size_t) r]].spec, this);
        return;
    }
    if (r < 0 || part == 0) return;
    const int slot = rows[(size_t) r];
    if (part == 1)
    {
        const bool on = ! snap.bands[(size_t) vl][(size_t) slot].enabled;
        proc.setBandEnabled (vl, slot, on);
        snap.bands[(size_t) vl][(size_t) slot].enabled = on;
    }
    else
    {
        const bool same = proc.getListenBand() == slot && proc.getListenLane() == vl;
        proc.setListen (vl, same ? -1 : slot);
    }
    repaint();
}

void BandList::paint (juce::Graphics& g)
{
    const float s = scale;
    auto bounds = getLocalBounds().toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, 8.0f * s);
    g.setColour (panelEdge);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 8.0f * s, 1.0f);

    auto head = bounds.reduced (12.0f * s, 6.0f * s).removeFromTop (20.0f * s);
    g.setColour (textDim);
    g.setFont (juce::FontOptions (10.5f * s, juce::Font::bold));
    g.drawText ("CORRECTIONS", head, juce::Justification::centredLeft);
    g.drawText ("CUT NOW", head.withTrimmedRight (40.0f * s), juce::Justification::centredRight);
    if (snap.midSide)
        for (int t = 0; t < 2; ++t)
        {
            const auto ta = tabArea (t);
            const bool on = lane == t;
            g.setColour (on ? accent.withAlpha (0.25f) : (hoverPart == 10 + t ? grid.brighter (0.2f) : grid));
            g.fillRoundedRectangle (ta, 5.0f * s);
            g.setColour (on ? accent.brighter (0.3f) : textDim);
            g.drawText (t == 0 ? "MID" : "SIDE", ta, juce::Justification::centred);
        }

    if (rows.empty())
    {
        g.setColour (textDim);
        g.setFont (juce::FontOptions (13.0f * s));
        g.drawFittedText (snap.midSide && lane == 1 ? "Nothing learned for the sides yet."
                                                     : "Nothing learned yet.\nPress WHOLE SONG, or LEARN and play the part.\nFOLLOW works right away.",
                          bounds.reduced (16 * s).toNearestInt(), juce::Justification::centred, 4);
        return;
    }

    const int vl = viewLane();
    const int listen = proc.getListenLane() == vl ? proc.getListenBand() : -1;
    for (int r = 0; r < (int) rows.size(); ++r)
    {
        const auto rb = rowBounds (r);
        if (rb.getBottom() > bounds.getBottom() + 1.0f) break;
        const int slot = rows[(size_t) r];
        const auto& b = snap.bands[(size_t) vl][(size_t) slot];
        const bool enabled = b.enabled;
        const auto col = bandColour (b.spec.kind);
        const auto name = bandName (b.spec), detail = bandDetail (b.spec);
        const float cut = b.cutDb, maxCut = std::min (15.0f, b.spec.maxCut * amount);

        g.setColour (r == hoverRow ? grid.brighter (0.1f) : grid.withAlpha (0.6f));
        g.fillRoundedRectangle (rb, 6.0f * s);

        auto sw = switchArea (rb).withSizeKeepingCentre (26.0f * s, 14.0f * s);
        g.setColour (enabled ? col.withAlpha (0.85f) : panelEdge);
        g.fillRoundedRectangle (sw, sw.getHeight() * 0.5f);
        const float kx = enabled ? sw.getRight() - sw.getHeight() + 2 * s : sw.getX() + 2 * s;
        g.setColour (enabled ? bgBottom : textDim);
        g.fillEllipse (kx, sw.getY() + 2 * s, sw.getHeight() - 4 * s, sw.getHeight() - 4 * s);

        auto body = rb.withTrimmedLeft (44.0f * s).withTrimmedRight (38.0f * s);
        auto meter = body.removeFromRight (96.0f * s);
        g.setColour (enabled ? text : textDim);
        g.setFont (juce::FontOptions (13.0f * s, juce::Font::bold));
        if (rb.getHeight() < 31.0f * s)
        {
            const float nw = juce::GlyphArrangement::getStringWidth (juce::FontOptions (13.0f * s, juce::Font::bold), name) + 10.0f * s;
            g.drawText (name, body, juce::Justification::centredLeft, true);
            g.setColour (textDim);
            g.setFont (juce::FontOptions (10.5f * s));
            g.drawText (detail, body.withTrimmedLeft (nw), juce::Justification::centredLeft, true);
        }
        else
        {
            g.drawText (name, body.withTrimmedBottom (body.getHeight() * 0.45f), juce::Justification::bottomLeft, true);
            g.setColour (textDim);
            g.setFont (juce::FontOptions (10.5f * s));
            g.drawText (detail, body.withTrimmedTop (body.getHeight() * 0.55f), juce::Justification::topLeft, true);
        }

        auto bar = meter.withSizeKeepingCentre (meter.getWidth(), 6.0f * s).withTrimmedRight (36.0f * s);
        g.setColour (bgBottom);
        g.fillRoundedRectangle (bar, 3.0f * s);
        const float fullDb = 12.0f;
        g.setColour (col.withAlpha (enabled ? 0.95f : 0.3f));
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, cut / fullDb)), 3.0f * s);
        const float tx = bar.getX() + bar.getWidth() * juce::jlimit (0.0f, 1.0f, maxCut / fullDb);
        g.setColour (textDim);
        g.drawVerticalLine ((int) tx, bar.getY() - 3 * s, bar.getBottom() + 3 * s);
        g.setColour (enabled ? text : textDim);
        g.setFont (juce::FontOptions (11.0f * s));
        g.drawText (cut >= 0.05f ? "-" + juce::String (cut, 1) : "0.0", meter.withTrimmedLeft (meter.getWidth() - 34.0f * s), juce::Justification::centredRight);

        auto la = listenArea (rb).withSizeKeepingCentre (24.0f * s, 20.0f * s);
        const bool on = listen == slot;
        g.setColour (on ? col.withAlpha (0.3f) : (hoverRow == r && hoverPart == 2 ? panelEdge : juce::Colours::transparentBlack));
        g.fillRoundedRectangle (la, 4.0f * s);
        g.setColour (on ? col : textDim);
        juce::Path hp;
        const auto c = la.getCentre();
        const float rr = 6.0f * s;
        hp.addCentredArc (c.x, c.y + 1 * s, rr, rr, 0, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
        g.strokePath (hp, juce::PathStrokeType (1.6f * s));
        g.fillRoundedRectangle (c.x - rr - 1.5f * s, c.y, 3.5f * s, 6 * s, 1.2f * s);
        g.fillRoundedRectangle (c.x + rr - 2.0f * s, c.y, 3.5f * s, 6 * s, 1.2f * s);
    }
}

//==============================================================================
static constexpr float kRangeMin = 200.0f, kRangeMax = 20000.0f;

RangeSlider::RangeSlider (SynthTameProcessor& p) : proc (p)
{
    lo = p.apvts.getParameter ("lo");
    hi = p.apvts.getParameter ("hi");
    setTooltip ("Where FOLLOW works. Drag the round handles. Double-click a handle to reset it.");
    startTimerHz (20);
}

juce::Rectangle<float> RangeSlider::track() const
{
    auto r = getLocalBounds().toFloat().reduced (10.0f * scale, 0);
    return r.withSizeKeepingCentre (r.getWidth(), 4.0f * scale).translated (0, 4.0f * scale);
}
float RangeSlider::xFor (float hz) const
{
    const auto t = track();
    return t.getX() + t.getWidth() * std::log (hz / kRangeMin) / std::log (kRangeMax / kRangeMin);
}
float RangeSlider::hzFor (float x) const
{
    const auto t = track();
    const float f = juce::jlimit (0.0f, 1.0f, (x - t.getX()) / t.getWidth());
    return kRangeMin * std::pow (kRangeMax / kRangeMin, f);
}
int RangeSlider::handleAt (juce::Point<float> p) const
{
    const float y = track().getCentreY();
    const float xl = xFor (lo->convertFrom0to1 (lo->getValue())), xh = xFor (hi->convertFrom0to1 (hi->getValue()));
    const float dl = p.getDistanceFrom ({ xl, y }), dh = p.getDistanceFrom ({ xh, y });
    const float lim = 14.0f * scale;
    if (dl > lim && dh > lim) return -1;
    return dl <= dh ? 0 : 1;
}

void RangeSlider::paint (juce::Graphics& g)
{
    const float s = scale;
    const auto t = track();
    const float vlo = lo->convertFrom0to1 (lo->getValue()), vhi = hi->convertFrom0to1 (hi->getValue());
    const float xl = xFor (vlo), xh = xFor (vhi);
    g.setColour (grid.brighter (0.15f));
    g.fillRoundedRectangle (t, t.getHeight() * 0.5f);
    g.setColour (cFollow.withAlpha (0.85f));
    g.fillRoundedRectangle (juce::Rectangle<float> (xl, t.getY(), std::max (0.0f, xh - xl), t.getHeight()), t.getHeight() * 0.5f);

    for (int k = 0; k < 2; ++k)
    {
        const float x = k == 0 ? xl : xh;
        const bool hot = drag == k || hover == k;
        const float r = (hot ? 7.5f : 6.5f) * s;
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillEllipse (x - r, t.getCentreY() - r + 1.5f * s, r * 2, r * 2);
        g.setColour (cFollow);
        g.fillEllipse (x - r, t.getCentreY() - r, r * 2, r * 2);
        g.setColour (hot ? text : cFollow.brighter (0.4f));
        g.drawEllipse (x - r + 0.75f, t.getCentreY() - r + 0.75f, r * 2 - 1.5f, r * 2 - 1.5f, hot ? 1.5f : 1.0f);
    }
    g.setFont (juce::FontOptions (11.0f * s, juce::Font::bold));
    g.setColour (textDim);
    auto lab = getLocalBounds().toFloat().reduced (4.0f * s, 0).removeFromTop (16.0f * s);
    g.drawText ("RANGE", getLocalBounds().toFloat().removeFromBottom (12.0f * s).translated (0, 2.0f * s), juce::Justification::centred);
    g.setColour (text);
    g.drawText (hzText (vlo), lab, juce::Justification::centredLeft);
    g.drawText (hzText (vhi), lab, juce::Justification::centredRight);
}

void RangeSlider::mouseMove (const juce::MouseEvent& e)
{
    const int h = handleAt (e.position);
    if (h != hover) { hover = h; repaint(); }
    setMouseCursor (h >= 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}
void RangeSlider::mouseDown (const juce::MouseEvent& e)
{
    drag = handleAt (e.position);
    if (drag < 0)
    {
        // click on the track: move the nearer handle there
        const float hz = hzFor (e.position.x);
        const float vlo = lo->convertFrom0to1 (lo->getValue()), vhi = hi->convertFrom0to1 (hi->getValue());
        drag = std::abs (std::log (hz / vlo)) < std::abs (std::log (hz / vhi)) ? 0 : 1;
    }
    (drag == 0 ? lo : hi)->beginChangeGesture();
    mouseDrag (e);
}
void RangeSlider::mouseDrag (const juce::MouseEvent& e)
{
    if (drag < 0) return;
    float hz = hzFor (e.position.x);
    const float vlo = lo->convertFrom0to1 (lo->getValue()), vhi = hi->convertFrom0to1 (hi->getValue());
    if (drag == 0) hz = std::min (hz, vhi / 1.5f);
    else           hz = std::max (hz, vlo * 1.5f);
    auto* p = drag == 0 ? lo : hi;
    p->setValueNotifyingHost (p->convertTo0to1 (hz));
    repaint();
}
void RangeSlider::mouseUp (const juce::MouseEvent&)
{
    if (drag >= 0) (drag == 0 ? lo : hi)->endChangeGesture();
    drag = -1;
}
void RangeSlider::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int h = handleAt (e.position);
    if (h < 0) return;
    auto* p = h == 0 ? lo : hi;
    p->setValueNotifyingHost (p->getDefaultValue());
}

//==============================================================================
SynthTameEditor::SynthTameEditor (SynthTameProcessor& p)
    : AudioProcessorEditor (p), proc (p), spectrum (p), bandList (p), range (p)
{
    setLookAndFeel (&lnf);
    addAndMakeVisible (spectrum);
    addAndMakeVisible (bandList);
    addAndMakeVisible (range);

    auto setupKnob = [this] (Knob& k, const char* id, const char* name, juce::Colour col)
    {
        k.slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 18);
        k.slider.setColour (juce::Slider::rotarySliderFillColourId, col);
        k.slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        k.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, id, k.slider);
        k.label.setText (name, juce::dontSendNotification);
        k.label.setJustificationType (juce::Justification::centred);
        k.label.setColour (juce::Label::textColourId, textDim);
        addAndMakeVisible (k.slider);
        addAndMakeVisible (k.label);
    };
    setupKnob (amount, "amount", "AMOUNT", cNote);
    setupKnob (depth, "depth", "DEPTH", cFollow);
    setupKnob (sens, "sens", "SENSITIVITY", cFollow);
    setupKnob (output, "out", "OUTPUT", accent);
    amount.slider.textFromValueFunction = [] (double v) { return juce::String ((int) std::lround (v)) + " %"; };
    sens.slider.textFromValueFunction = [] (double v) { return juce::String ((int) std::lround (v)) + " %"; };
    depth.slider.textFromValueFunction = [] (double v) { return juce::String (v, 1) + " dB"; };
    for (auto* k : { &amount, &sens, &depth }) k->slider.updateText();
    amount.slider.setDoubleClickReturnValue (true, 100.0);
    depth.slider.setDoubleClickReturnValue (true, 6.0);
    sens.slider.setDoubleClickReturnValue (true, 50.0);
    output.slider.setDoubleClickReturnValue (true, 0.0);
    amount.slider.setTooltip ("How hard the LEARNED corrections work. 100% brings each problem back to normal.");
    depth.slider.setTooltip ("FOLLOW: the most it may cut at any one frequency.");
    sens.slider.setTooltip ("FOLLOW: how little a peak has to stick out to be caught. Higher = catches more.");
    output.slider.setTooltip ("Output level.");

    learnBtn.setColour (juce::TextButton::buttonOnColourId, accent);
    learnBtn.setTooltip ("Starts over: press, then play a part. Press again when it's done.");
    learnBtn.onClick = [this]
    {
        if (proc.isLearning() && proc.getLearnMode() == SynthTameProcessor::modeFresh) proc.stopLearning();
        else proc.startLearning (false);
    };
    addBtn.setColour (juce::TextButton::buttonOnColourId, accent);
    addBtn.setTooltip ("Learn another section and ADD its corrections to the ones you have.");
    addBtn.onClick = [this]
    {
        if (proc.isLearning() && proc.getLearnMode() == SynthTameProcessor::modeAdd) proc.stopLearning();
        else proc.startLearning (true);
    };
    wholeBtn.setColour (juce::TextButton::buttonOnColourId, accent);
    wholeBtn.setTooltip ("Learns the whole song in one go. In REAPER, a synth already rendered to audio is read straight away. "
                         "A MIDI track (the synth plays live): press play and let the song run; it stops by itself at the end.");
    wholeBtn.onClick = [this]
    {
        const int ws = proc.getWholeState();
        if (ws != SynthTameProcessor::wholeIdle) proc.cancelWholeSong();
        else if (proc.isLearning() && proc.getLearnMode() == SynthTameProcessor::modeWhole) proc.stopLearning();
        else proc.startWholeSong();
    };
    clearBtn.setColour (juce::TextButton::buttonOnColourId, cNote);
    clearBtn.setTooltip ("Forget everything learned (FOLLOW keeps working).");
    clearBtn.onClick = [this] { proc.clearBands(); };

    saveBtn.setTooltip ("Save what was learned to a file.");
    loadBtn.setTooltip ("Load a saved profile.");
    saveBtn.onClick = [this] { saveProfile(); };
    loadBtn.onClick = [this] { loadProfile(); };

    deltaBtn.setClickingTogglesState (true);
    deltaBtn.setColour (juce::TextButton::buttonOnColourId, cPeak);
    deltaBtn.setTooltip ("Listen only to what SynthTame removes (learned + FOLLOW).");
    deltaAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "delta", deltaBtn);

    followBtn.setClickingTogglesState (true);
    followBtn.setColour (juce::TextButton::buttonOnColourId, cFollow);
    followBtn.setTooltip ("FOLLOW chases resonances as they move: filter sweeps, whistling chords, fizzy supersaws. Needs no learning.");
    followAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "follow", followBtn);
    followListenBtn.setClickingTogglesState (true);
    followListenBtn.setColour (juce::TextButton::buttonOnColourId, cFollow);
    followListenBtn.setTooltip ("Hear only what FOLLOW removes.");
    followListenAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "flisten", followListenBtn);

    autoGainBtn.setClickingTogglesState (true);
    autoGainBtn.setColour (juce::TextButton::buttonOnColourId, cFizz);
    autoGainBtn.setTooltip ("Makes up the level the cuts remove (up to +6 dB), so bypass comparisons are fair.");
    autoGainAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, "autogain", autoGainBtn);

    for (auto* b : { &stereoBtn, &msBtn }) b->setColour (juce::TextButton::buttonOnColourId, accent);
    stereoBtn.setTooltip ("Left and right are corrected together.");
    msBtn.setTooltip ("The centre and the sides are learned and corrected separately. Wide supersaws often get harsh only in the sides.");
    stereoBtn.onClick = [this] { if (auto* prm = proc.apvts.getParameter ("ms")) prm->setValueNotifyingHost (0.0f); };
    msBtn.onClick     = [this] { if (auto* prm = proc.apvts.getParameter ("ms")) prm->setValueNotifyingHost (1.0f); };

    const char* speedNames[] = { "SMOOTH", "NORMAL", "FAST" };
    const char* speedTips[] = { "Slower, gentler moves: pads, long chords.", "The default.", "Quicker moves: plucks, fast arps, aggressive leads." };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = speedBtns[(size_t) i];
        b.setButtonText (speedNames[i]);
        b.setTooltip (speedTips[i]);
        b.setColour (juce::TextButton::buttonOnColourId, accent);
        b.onClick = [this, i] { if (auto* prm = proc.apvts.getParameter ("speed")) prm->setValueNotifyingHost (prm->convertTo0to1 ((float) i)); };
    }

    for (auto* b : { &learnBtn, &addBtn, &wholeBtn, &clearBtn, &saveBtn, &loadBtn, &deltaBtn, &followBtn, &followListenBtn,
                     &autoGainBtn, &stereoBtn, &msBtn })
        addAndMakeVisible (*b);
    for (auto& b : speedBtns) addAndMakeVisible (b);

    const int savedW = juce::jlimit (760, 2100, proc.editorWidth.load());
    const int savedH = juce::jlimit (500, 1370, proc.editorHeight.load());
    setResizable (true, true);
    setResizeLimits (760, 500, 2100, 1370);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio (980.0 / 640.0);
    setSize (savedW, (int) std::lround (savedW * 640.0 / 980.0));
    juce::ignoreUnused (savedH);
    sizeRestored = true;
    startTimerHz (30);
}

SynthTameEditor::~SynthTameEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void SynthTameEditor::saveProfile()
{
    chooser = std::make_unique<juce::FileChooser> ("Save SynthTame profile",
                                                   juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("SynthTame profile.synthtame"),
                                                   "*.synthtame");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this] (const juce::FileChooser& fc)
                          {
                              auto f = fc.getResult();
                              if (f == juce::File()) return;
                              if (! f.hasFileExtension ("synthtame")) f = f.withFileExtension ("synthtame");
                              auto t = proc.bandsToTree();
                              if (auto xml = t.createXml()) xml->writeTo (f);
                          });
}

void SynthTameEditor::loadProfile()
{
    chooser = std::make_unique<juce::FileChooser> ("Load SynthTame profile",
                                                   juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.synthtame");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (! f.existsAsFile()) return;
                              if (auto xml = juce::XmlDocument::parse (f))
                              {
                                  if (proc.isLearning()) proc.stopLearning();
                                  proc.bandsFromTree (juce::ValueTree::fromXml (*xml));
                              }
                          });
}

static juce::String timeText (float sec)
{
    const int s = (int) sec;
    return s >= 60 ? juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2) : juce::String (s) + " s";
}

void SynthTameEditor::timerCallback()
{
    const auto snap = proc.getSnapshot();
    const float amt = proc.apvts.getRawParameterValue ("amount")->load() * 0.01f;
    bandList.update (snap, amt);
    spectrum.update (snap, amt, bandList.viewLane(), proc.apvts.getRawParameterValue ("lo")->load(), proc.apvts.getRawParameterValue ("hi")->load());

    const int sp = (int) proc.apvts.getRawParameterValue ("speed")->load();
    for (int i = 0; i < 3; ++i) speedBtns[(size_t) i].setToggleState (i == sp, juce::dontSendNotification);
    const bool ms = proc.isMidSide();
    stereoBtn.setToggleState (! ms, juce::dontSendNotification);
    msBtn.setToggleState (ms, juce::dontSendNotification);
    const bool followOn = proc.apvts.getRawParameterValue ("follow")->load() > 0.5f;
    for (auto* k : { &depth, &sens }) k->slider.setEnabled (followOn);
    range.setAlpha (followOn ? 1.0f : 0.45f);

    int nb = 0;
    for (const auto& lane : snap.bands) for (const auto& b : lane) if (b.active) ++nb;
    const bool learning = proc.isLearning();
    const int mode = proc.getLearnMode();
    const int ws = proc.getWholeState();
    const bool fresh = learning && mode == SynthTameProcessor::modeFresh;
    const bool adding = learning && mode == SynthTameProcessor::modeAdd;
    const bool wholeListening = learning && mode == SynthTameProcessor::modeWhole;
    const bool wholeBusy = ws != SynthTameProcessor::wholeIdle || wholeListening;

    learnBtn.setToggleState (fresh, juce::dontSendNotification);
    learnBtn.setButtonText (fresh ? "STOP LEARNING" : (nb > 0 ? "LEARN AGAIN" : "LEARN"));
    addBtn.setToggleState (adding, juce::dontSendNotification);
    addBtn.setButtonText (adding ? "STOP ADDING" : "ADD SECTION");
    wholeBtn.setToggleState (wholeBusy, juce::dontSendNotification);
    wholeBtn.setButtonText (wholeListening ? "STOP" : (ws != SynthTameProcessor::wholeIdle ? "CANCEL" : "WHOLE SONG"));

    const float secs = proc.learnedSeconds();
    const juce::String soFar = juce::String (nb) + (nb == 1 ? " correction" : " corrections") + " so far.";
    const juce::String midiNote = proc.hasTimelineNotes() ? " Reading this track's MIDI notes." : juce::String();
    juce::String st;
    if (ws == SynthTameProcessor::wholeReading)
        st = "Reading the synth from this track... " + juce::String ((int) (proc.getWholeProgress() * 100)) + "%";
    else if (ws == SynthTameProcessor::wholeAnalysing)
        st = "Learning the whole song... " + juce::String ((int) (proc.getWholeProgress() * 100)) + "%";
    else if (ws == SynthTameProcessor::wholeArmed)
        st = "Press play: SynthTame listens to the whole song and stops by itself when playback stops.";
    else if (wholeListening)
        st = "Listening to the whole song: " + timeText (secs) + " of sound, " + soFar + midiNote;
    else if (learning)
    {
        if (secs < 4.0f) st = adding ? "Adding: play the section. Earlier corrections stay." : "Listening... play the part.";
        else st = (adding ? "Adding: " : "Listening: ") + timeText (secs) + " of sound, " + soFar
                  + (adding ? " Press STOP ADDING when done." : " Press STOP LEARNING when done.");
    }
    else if (proc.getWholeMessage().isNotEmpty())
        st = proc.getWholeMessage();
    else if (proc.getListenBand() >= 0)
        st = "Listening to what one correction removes. Click its headphones again to go back.";
    else if (nb > 0)
        st = juce::String (nb) + (nb == 1 ? " correction" : " corrections") + " learned. AMOUNT sets how hard they work. Right-click one to remove it.";
    else
        st = "FOLLOW is already working. Press WHOLE SONG to also learn the fixed problems.";
    if (snap.makeupDb > 0.05f && ! learning && ws == SynthTameProcessor::wholeIdle && proc.getListenBand() < 0)
        st << "   Auto gain +" << juce::String (snap.makeupDb, 1) << " dB";
    if (st != status) { status = st; repaint (learnStrip); }

    pulse += 0.12f;
    const auto pulsing = accent.interpolatedWith (text, 0.25f + 0.25f * std::sin (pulse));
    learnBtn.setColour (juce::TextButton::buttonOnColourId, fresh ? pulsing : accent);
    addBtn.setColour (juce::TextButton::buttonOnColourId, adding ? pulsing : accent);
    wholeBtn.setColour (juce::TextButton::buttonOnColourId, wholeBusy ? pulsing : accent);
}

void SynthTameEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (bgTop, 0, 0, bgBottom, 0, (float) getHeight(), false));
    g.fillAll();

    const float s = scale;
    auto header = getLocalBounds().removeFromTop ((int) (46 * s)).reduced ((int) (16 * s), 0);
    const auto titleFont = juce::Font (juce::FontOptions (22.0f * s, juce::Font::bold));
    g.setFont (titleFont);
    g.setColour (text);
    g.drawText ("Synth", header, juce::Justification::centredLeft);
    const int w1 = juce::GlyphArrangement::getStringWidthInt (titleFont, "Synth");
    g.setColour (accent);
    g.drawText ("Tame", header.withTrimmedLeft (w1), juce::Justification::centredLeft);
    const int w2 = juce::GlyphArrangement::getStringWidthInt (titleFont, "Tame");
    g.setColour (textDim);
    g.setFont (juce::FontOptions (12.0f * s));
    g.drawText ("synth resonance and fizz tamer", header.withTrimmedLeft (w1 + w2 + (int) (12 * s)), juce::Justification::centredLeft);

    auto box = [&] (juce::Rectangle<int> r)
    {
        g.setColour (panel);
        g.fillRoundedRectangle (r.toFloat(), 8.0f * s);
        g.setColour (panelEdge);
        g.drawRoundedRectangle (r.toFloat().reduced (0.5f), 8.0f * s, 1.0f);
    };
    box (learnStrip);
    auto stText = learnStrip.reduced ((int) (12 * s), 0)
                            .withTrimmedLeft (wholeBtn.getRight() - learnStrip.getX())
                            .withTrimmedRight (learnStrip.getRight() - clearBtn.getX() + (int) (8 * s));
    g.setColour (proc.isLearning() || proc.getWholeState() != SynthTameProcessor::wholeIdle ? text : textDim.brighter (0.25f));
    g.setFont (juce::FontOptions (12.0f * s));
    g.drawFittedText (status, stText, juce::Justification::centredLeft, 3, 0.85f);

    box (controlPanel);
    g.setColour (cFollow.withAlpha (0.06f));
    g.fillRoundedRectangle (followBox.toFloat(), 6.0f * s);
    g.setColour (cFollow.withAlpha (0.35f));
    g.drawRoundedRectangle (followBox.toFloat().reduced (0.5f), 6.0f * s, 1.0f);
    g.setColour (textDim);
    g.setFont (juce::FontOptions (10.5f * s, juce::Font::bold));
    g.drawText ("CHANNELS", modeBox.withHeight ((int) (14 * s)), juce::Justification::centred);
    g.drawText ("SPEED", modeBox.withTrimmedTop (modeBox.getHeight() / 2).withHeight ((int) (14 * s)).translated (0, (int) (2 * s)), juce::Justification::centred);
}

void SynthTameEditor::resized()
{
    if (sizeRestored)
    {
        proc.editorWidth.store (getWidth());
        proc.editorHeight.store (getHeight());
    }

    scale = std::min (getWidth() / 980.0f, getHeight() / 640.0f);
    lnf.scale = scale;
    spectrum.scale = bandList.scale = range.scale = scale;
    const float s = scale;
    const auto S = [s] (float v) { return (int) std::lround (v * s); };

    auto r = getLocalBounds();
    auto header = r.removeFromTop (S (46)).reduced (S (16), S (10));
    deltaBtn.setBounds (header.removeFromRight (S (74)));
    header.removeFromRight (S (8));
    loadBtn.setBounds (header.removeFromRight (S (112)));
    header.removeFromRight (S (6));
    saveBtn.setBounds (header.removeFromRight (S (112)));

    r.reduce (S (12), 0);
    r.removeFromBottom (S (12));

    learnStrip = r.removeFromTop (S (60));
    {
        auto ls = learnStrip.reduced (S (10), S (12));
        learnBtn.setBounds (ls.removeFromLeft (S (128)));
        ls.removeFromLeft (S (6));
        addBtn.setBounds (ls.removeFromLeft (S (118)));
        ls.removeFromLeft (S (6));
        wholeBtn.setBounds (ls.removeFromLeft (S (112)));
        clearBtn.setBounds (ls.removeFromRight (S (70)));
    }
    r.removeFromTop (S (10));

    controlPanel = r.removeFromBottom (S (150));
    r.removeFromBottom (S (10));

    auto listArea = r.removeFromRight (juce::jmax (S (350), (int) (r.getWidth() * 0.4f)));
    r.removeFromRight (S (10));
    spectrum.setBounds (r);
    bandList.setBounds (listArea);

    auto cp = controlPanel.reduced (S (12), S (10));
    auto knobCell = [&] (Knob& k, juce::Rectangle<int> cell)
    {
        k.label.setFont (juce::FontOptions (10.5f * s, juce::Font::bold));
        k.label.setBounds (cell.removeFromTop (S (16)));
        k.slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, cell.getWidth(), S (18));
        k.slider.setBounds (cell);
        k.slider.sendLookAndFeelChange();
    };
    knobCell (amount, cp.removeFromLeft (S (100)));
    cp.removeFromLeft (S (12));

    followBox = cp.removeFromLeft (S (440));
    {
        auto fb = followBox.reduced (S (10), S (8));
        auto col = fb.removeFromLeft (S (92));
        const int bh = S (30);
        auto c2 = col.withSizeKeepingCentre (col.getWidth(), bh * 2 + S (10));
        followBtn.setBounds (c2.removeFromTop (bh));
        c2.removeFromTop (S (10));
        followListenBtn.setBounds (c2.removeFromTop (bh));
        fb.removeFromLeft (S (8));
        knobCell (depth, fb.removeFromLeft (S (88)));
        knobCell (sens, fb.removeFromLeft (S (88)));
        fb.removeFromLeft (S (6));
        range.setBounds (fb.withSizeKeepingCentre (fb.getWidth(), S (52)));
    }
    cp.removeFromLeft (S (12));

    modeBox = cp.removeFromLeft (S (186));
    {
        auto mb = modeBox;
        auto top = mb.removeFromTop (mb.getHeight() / 2);
        top.removeFromTop (S (16));
        top = top.withSizeKeepingCentre (top.getWidth(), S (30));
        stereoBtn.setBounds (top.removeFromLeft (top.getWidth() / 2 - S (3)));
        top.removeFromLeft (S (6));
        msBtn.setBounds (top);
        mb.removeFromTop (S (18));
        auto bt = mb.withSizeKeepingCentre (mb.getWidth(), S (30));
        const int bw = (bt.getWidth() - S (12)) / 3;
        for (auto& b : speedBtns) { b.setBounds (bt.removeFromLeft (bw)); bt.removeFromLeft (S (6)); }
    }
    cp.removeFromLeft (S (12));
    auto right = cp;
    autoGainBtn.setBounds (right.removeFromRight (S (92)).withSizeKeepingCentre (S (92), S (34)));
    right.removeFromRight (S (4));
    knobCell (output, right);
}
