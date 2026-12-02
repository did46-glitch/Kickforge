#pragma once

#include "FxPanels.h"

namespace ui
{
using SliderAtt = juce::AudioProcessorValueTreeState::SliderAttachment;

//==============================================================================
// Waveform with draggable start / end markers (or the oscillator wave)
class WaveEditor : public juce::Component
{
public:
    explicit WaveEditor (KickForgeAudioProcessor& p) : proc (p) {}

    void setLayer (int l) { layer = l; cachedVersion = -1; repaint(); }

    void tick()
    {
        const int sv = proc.getSampleVersion (layer);
        const float pg = proc.getVoiceProgress (layer);
        if (sv != lastSv || pg >= 0.0f || lastPg >= 0.0f) repaint();
        lastSv = sv;
        lastPg = pg;
    }

    void paint (juce::Graphics& g) override
    {
        const auto accent = layerColour (layer);
        const auto b = getLocalBounds().toFloat();
        g.setColour (panel2.darker (0.35f));
        g.fillRoundedRectangle (b, 8.0f);
        area = b.reduced (6.0f, 18.0f);

        g.setColour (ink.withAlpha (0.05f));
        for (int i = 1; i < 4; ++i)
            g.drawHorizontalLine ((int) (area.getY() + area.getHeight() * (float) i / 4.0f), area.getX(), area.getRight());

        const bool osc = proc.getReal (kf::layerIdx (layer, kf::LP_SRC)) > 0.5f;

        if (osc)
        {
            const int wv = (int) std::lround (proc.getReal (kf::layerIdx (layer, kf::LP_WAVE)));
            juce::Path p;
            for (int x = 0; x <= (int) area.getWidth(); ++x)
            {
                float ph = (float) x / area.getWidth() * 2.0f;
                ph -= std::floor (ph);
                const float y = area.getCentreY() - kf::oscWave (wv, ph) * area.getHeight() * 0.42f;
                if (x == 0) p.startNewSubPath (area.getX(), y); else p.lineTo (area.getX() + (float) x, y);
            }
            g.setColour (accent);
            g.strokePath (p, juce::PathStrokeType (2.2f));
            g.setColour (textLo);
            g.setFont (11.0f);
            g.drawText ("Oscillator layer - plays for " + fmtValue (kf::kLayerInfo[kf::LP_LEN], proc.getReal (kf::layerIdx (layer, kf::LP_LEN))),
                        getLocalBounds().reduced (10, 4), juce::Justification::topLeft);
            return;
        }

        const auto smp = proc.getSample (layer);

        if (smp == nullptr)
        {
            g.setColour (textLo);
            g.setFont (13.0f);
            g.drawText ("Drop a sample onto the layer, or click its name to load one", getLocalBounds(), juce::Justification::centred);
            return;
        }

        const int w = juce::jmax (1, (int) area.getWidth());
        const int ver = proc.getSampleVersion (layer);
        if (ver != cachedVersion || w != cachedW) buildPeaks (*smp, w, ver);

        lenMs = (double) smp->audio.getNumSamples() / smp->sampleRate * 1000.0;
        const float startMs = proc.getReal (kf::layerIdx (layer, kf::LP_START)), endMs = proc.getReal (kf::layerIdx (layer, kf::LP_END));
        const float xs = msToX (startMs), xe = msToX ((float) lenMs - endMs);
        const float mid = area.getCentreY(), amp = area.getHeight() * 0.5f * 0.92f;

        for (int x = 0; x < w; ++x)
        {
            const float px = area.getX() + (float) x;
            const bool inside = px >= xs && px <= xe;
            g.setColour (accent.withAlpha (inside ? 0.85f : 0.18f));
            g.drawVerticalLine ((int) px, mid - pkMax[(size_t) x] * amp, mid - pkMin[(size_t) x] * amp);
        }

        g.setColour (bg.withAlpha (0.35f));
        g.fillRect (area.getX(), area.getY(), std::max (0.0f, xs - area.getX()), area.getHeight());
        g.fillRect (xe, area.getY(), std::max (0.0f, area.getRight() - xe), area.getHeight());

        g.setColour (hot.withAlpha (0.45f));   // handle between the markers: drag it to move start and end together
        g.fillRoundedRectangle (xs + 6.0f, area.getY() - 9.0f, std::max (2.0f, xe - xs - 12.0f), 4.0f, 2.0f);

        for (float xm : { xs, xe })
        {
            g.setColour (hot);
            g.drawLine (xm, area.getY() - 6.0f, xm, area.getBottom(), 1.5f);
            g.fillRoundedRectangle (xm - 5.0f, area.getY() - 12.0f, 10.0f, 10.0f, 2.0f);
        }

        const float pre = proc.getReal (kf::layerIdx (layer, kf::LP_PRE)), tail = proc.getReal (kf::layerIdx (layer, kf::LP_TAIL));
        g.setColour (textLo);
        g.setFont (11.0f);
        g.drawText ("sample " + juce::String (juce::roundToInt (lenMs)) + " ms   start " + fmtValue (kf::kLayerInfo[kf::LP_START], startMs)
                        + "   end trim " + fmtValue (kf::kLayerInfo[kf::LP_END], endMs)
                        + (pre > 0.5f ? "   silence before " + fmtValue (kf::kLayerInfo[kf::LP_PRE], pre) : juce::String())
                        + (tail > 0.5f ? "   silence after " + fmtValue (kf::kLayerInfo[kf::LP_TAIL], tail) : juce::String()),
                    getLocalBounds().reduced (10, 2), juce::Justification::bottomLeft);

        const float prog = proc.getVoiceProgress (layer);
        if (prog >= 0.0f)
        {
            const float px = area.getX() + prog * area.getWidth();
            g.setColour (ink.withAlpha (0.85f));
            g.drawLine (px, area.getY(), px, area.getBottom(), 1.5f);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = -1;
        if (proc.getSample (layer) == nullptr || proc.getReal (kf::layerIdx (layer, kf::LP_SRC)) > 0.5f) return;

        const float xs = msToX (proc.getReal (kf::layerIdx (layer, kf::LP_START)));
        const float xe = msToX ((float) lenMs - proc.getReal (kf::layerIdx (layer, kf::LP_END)));
        const float ds = std::fabs (e.position.x - xs), de = std::fabs (e.position.x - xe);
        if (std::min (ds, de) < 14.0f)
        {
            drag = ds <= de ? 0 : 1;
        }
        else if (e.position.x > xs && e.position.x < xe)   // the part between the markers moves both together
        {
            drag = 2;
            grabMs = (double) (e.position.x - area.getX()) / (double) std::max (1.0f, area.getWidth()) * lenMs;
            startAtGrab = proc.getReal (kf::layerIdx (layer, kf::LP_START));
            endAtGrab = proc.getReal (kf::layerIdx (layer, kf::LP_END));
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (drag < 0 || area.getWidth() < 4.0f) return;
        const double ms = (double) (e.position.x - area.getX()) / (double) area.getWidth() * lenMs;

        if (drag == 2)
        {
            const double delta = juce::jlimit (-(double) startAtGrab, (double) endAtGrab, ms - grabMs);
            proc.setReal (kf::layerIdx (layer, kf::LP_START), (float) ((double) startAtGrab + delta));
            proc.setReal (kf::layerIdx (layer, kf::LP_END), (float) ((double) endAtGrab - delta));
        }
        else if (drag == 0)
            proc.setReal (kf::layerIdx (layer, kf::LP_START),
                          (float) juce::jlimit (0.0, std::max (0.0, lenMs - proc.getReal (kf::layerIdx (layer, kf::LP_END)) - 4.0), ms));
        else
            proc.setReal (kf::layerIdx (layer, kf::LP_END),
                          (float) juce::jlimit (0.0, std::max (0.0, lenMs - proc.getReal (kf::layerIdx (layer, kf::LP_START)) - 4.0), lenMs - ms));

        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override { drag = -1; }

private:
    double grabMs = 0.0;
    float startAtGrab = 0.0f, endAtGrab = 0.0f;
    float msToX (float ms) const { return area.getX() + (float) (ms / std::max (1.0, lenMs)) * area.getWidth(); }

    void buildPeaks (const KickSample& s, int w, int ver)
    {
        cachedVersion = ver;
        cachedW = w;
        pkMin.assign ((size_t) w, 0.0f);
        pkMax.assign ((size_t) w, 0.0f);

        const int len = s.audio.getNumSamples();
        const float* d = s.audio.getReadPointer (0);
        float peak = 0.0f;
        for (int i = 0; i < len; ++i) peak = std::max (peak, std::fabs (d[i]));
        const float norm = peak > 0.0001f ? 1.0f / peak : 1.0f;

        for (int x = 0; x < w; ++x)
        {
            const int i0 = (int) ((juce::int64) x * len / w);
            const int i1 = std::max (i0 + 1, (int) ((juce::int64) (x + 1) * len / w));
            float mn = 0.0f, mx = 0.0f;
            for (int i = i0; i < i1 && i < len; ++i) { mn = std::min (mn, d[i]); mx = std::max (mx, d[i]); }
            pkMin[(size_t) x] = mn * norm;
            pkMax[(size_t) x] = mx * norm;
        }
    }

    KickForgeAudioProcessor& proc;
    int layer = 0, cachedVersion = -1, cachedW = 0, drag = -1, lastSv = -1;
    float lastPg = -1.0f;
    double lenMs = 1000.0;
    juce::Rectangle<float> area;
    std::vector<float> pkMin, pkMax;
};

//==============================================================================
class LayerPanel : public juce::Component, public Tickable
{
public:
    std::function<void (int)> onDrawCurve;

    explicit LayerPanel (KickForgeAudioProcessor& p) : proc (p), wave (p)
    {
        addAndMakeVisible (wave);
        title.setFont (juce::Font (14.0f, juce::Font::bold));
        addAndMakeVisible (title);

        drawBtn.setButtonText ("Draw volume curve");
        drawBtn.onClick = [this]
        {
            const int m = proc.firstFreeModulator();
            if (m < 0) return;
            proc.addRoute (m, kf::layerIdx (layer, kf::LP_AMP), 1, 1.0f);
            if (onDrawCurve) onDrawCurve (m);
        };
        addAndMakeVisible (drawBtn);

        setLayer (0);
    }

    void setLayer (int l)
    {
        layer = l;
        wave.setLayer (l);
        rebuild();
    }

    void tick() override
    {
        wave.tick();
        if ((int) std::lround (proc.getReal (kf::layerIdx (layer, kf::LP_SRC))) != src
            || (int) std::lround (proc.getReal (kf::layerIdx (layer, kf::LP_MODE))) != mode) rebuild();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto head = r.removeFromTop (26);
        drawBtn.setBounds (head.removeFromRight (150));
        head.removeFromRight (8);
        if (srcCombo != nullptr) srcCombo->setBounds (head.removeFromRight (130).reduced (0, 1));
        title.setBounds (head);
        r.removeFromTop (6);

        wave.setBounds (r.removeFromLeft (std::max (230, r.getWidth() / 3)));
        r.removeFromLeft (10);

        // rows of knobs, then the switches; if that is too tall for a small panel, the knobs are tried a little smaller
        const float scales[4] = { 1.0f, 0.9f, 0.8f, 0.7f };

        for (float sc : scales)
        {
            int x = r.getX(), y = r.getY(), rowH = 0, lastH = 0;
            std::vector<juce::Rectangle<int>> boxes;

            for (auto& it : items)
            {
                const float k = it.h >= 60 ? sc : 1.0f;
                const int w = (int) std::lround ((float) it.w * k), h = (int) std::lround ((float) it.h * k);

                if ((x + w > r.getRight() && x > r.getX()) || (h != lastH && rowH > 0 && h < 60 && lastH >= 60)) { x = r.getX(); y += rowH + 4; rowH = 0; }
                boxes.push_back ({ x, y, w, h });
                x += w + 2;
                rowH = std::max (rowH, h);
                lastH = h;
            }

            if (y + rowH <= r.getBottom() + 4 || sc == scales[3])
            {
                for (size_t i = 0; i < items.size(); ++i) items[i].c->setBounds (boxes[i]);
                break;
            }
        }
    }

private:
    struct Item { std::unique_ptr<juce::Component> c; int w, h; };

    void add (std::unique_ptr<juce::Component> c, int w, int h)
    {
        addAndMakeVisible (*c);
        items.push_back ({ std::move (c), w, h });
    }

    void rebuild()
    {
        items.clear();
        const auto col = layerColour (layer);
        src = (int) std::lround (proc.getReal (kf::layerIdx (layer, kf::LP_SRC)));
        mode = (int) std::lround (proc.getReal (kf::layerIdx (layer, kf::LP_MODE)));

        title.setText ("Layer " + juce::String (layer + 1), juce::dontSendNotification);
        title.setColour (juce::Label::textColourId, col);

        srcCombo.reset();
        srcCombo = std::make_unique<PCombo> (proc, kf::layerIdx (layer, kf::LP_SRC));
        addAndMakeVisible (*srcCombo);

        auto L = [this] (int p) { return kf::layerIdx (layer, p); };
        auto knob = [&] (int p, const char* name) { add (std::make_unique<PKnob> (proc, L (p), name, col), 62, 88); };

        knob (kf::LP_PITCH, "Pitch");

        if (src == 0)
        {
            knob (kf::LP_ROOT, "Root note");
            knob (kf::LP_PRE, "Pre-silence");
            knob (kf::LP_START, "Start");
            knob (kf::LP_END, "End trim");
            knob (kf::LP_TAIL, "Tail");
            knob (kf::LP_HPF, "Low cut");
            knob (kf::LP_PAN, "Pan");
            knob (kf::LP_STRETCH, "Stretch");
            knob (kf::LP_FADEOUT, "Fade out");
            knob (kf::LP_BOOST, "Boost");

            if (mode == 1)   // WSOLA stretching: grain size and search range can be tuned
            {
                knob (kf::LP_GRAIN, "Grain");
                knob (kf::LP_SEARCH, "Search");
            }

            add (std::make_unique<LabeledBox> ("Pitch mode", std::make_unique<PCombo> (proc, L (kf::LP_MODE))), 130, 44);
            add (std::make_unique<LabeledBox> ("", std::make_unique<PToggle> (proc, L (kf::LP_MSUB), "Uses master sub cut", col)), 170, 44);
        }
        else
        {
            // oscillators have no root note: they sit on C2, or follow the played note, then octave and pitch move them
            knob (kf::LP_OCT, "Octave");
            knob (kf::LP_LEN, "Length");
            knob (kf::LP_FADEOUT, "Fade out");
            knob (kf::LP_BOOST, "Boost");
            knob (kf::LP_HPF, "Low cut");
            knob (kf::LP_PAN, "Pan");
            add (std::make_unique<LabeledBox> ("Wave", std::make_unique<PCombo> (proc, L (kf::LP_WAVE))), 130, 44);
        }

        add (std::make_unique<LabeledBox> ("", std::make_unique<PToggle> (proc, L (kf::LP_KEY), "Follows MIDI note", col)), 150, 44);
        add (std::make_unique<LabeledBox> ("", std::make_unique<PToggle> (proc, L (kf::LP_GATE), "Stops with the note", col)), 150, 44);
        resized();
    }

    KickForgeAudioProcessor& proc;
    WaveEditor wave;
    int layer = 0, src = 0, mode = 0;
    juce::Label title;
    juce::TextButton drawBtn;
    std::unique_ptr<PCombo> srcCombo;
    std::vector<Item> items;
};

//==============================================================================
// One layer in the list: sample, folder, mute / solo, volume, meter
class LayerStrip : public juce::Component, public juce::FileDragAndDropTarget, public DragHoverSwitch
{
public:
    std::function<void (int)> onSelect, onReload;   // onReload: the layer was changed (Init, sample dropped): rebuild what shows it

    LayerStrip (KickForgeAudioProcessor& p, int index)
        : proc (p), slot (index), accent (layerColour (index)),
          muteBtn (p, kf::layerIdx (index, kf::LP_MUTE), "M", layerColour (index)),
          soloBtn (p, kf::layerIdx (index, kf::LP_SOLO), "S", layerColour (index)),
          lockBtn (p, kf::layerIdx (index, kf::LP_LOCK), "Lock", layerColour (index)),
          invBtn (p, kf::layerIdx (index, kf::LP_INV), "Inv", layerColour (index)),
          keyBtn (p, kf::layerIdx (index, kf::LP_KEY), "Key", layerColour (index)),
          vol (p, kf::layerIdx (index, kf::LP_LEVEL), "", layerColour (index), true, kf::layerIdx (index, kf::LP_AMP))
    {
        addMouseListener (this, true);
        onHover = [this] { if (onSelect) onSelect (slot); };
        vol.knob.isFader = true;

        sampleBtn.onClick = [this] { chooseSample(); };
        addAndMakeVisible (sampleBtn);

        diceBtn.setButtonText ("Rnd");
        diceBtn.onClick = [this] { proc.randomiseLayer (slot, true); refresh(); };
        addAndMakeVisible (diceBtn);

        initBtn.setButtonText ("Init");
        initBtn.onClick = [this]
        {
            if (! confirmInit)   // first click arms the button, the second one empties the layer
            {
                confirmInit = true;
                initBtn.setButtonText ("Sure?");
                juce::Component::SafePointer<LayerStrip> safe (this);
                juce::Timer::callAfterDelay (2500, [safe] { if (safe != nullptr) safe->disarmInit(); });
                return;
            }

            disarmInit();
            proc.initLayer (slot);
            refresh();
            if (onReload) onReload (slot); else if (onSelect) onSelect (slot);
        };
        addAndMakeVisible (initBtn);

        for (auto* b : { (juce::Component*) &muteBtn, (juce::Component*) &soloBtn, (juce::Component*) &lockBtn,
                         (juce::Component*) &invBtn, (juce::Component*) &keyBtn, (juce::Component*) &vol })
            addAndMakeVisible (*b);

        folderBtn.onClick = [this] { showFolderMenu(); };
        addAndMakeVisible (folderBtn);

        meter.accent = accent;
        meter.source = [this] { return proc.getLevel (slot); };
        addAndMakeVisible (meter);

        refresh();
    }

    void setSelected (bool s) { selected = s; repaint(); }
    void tick() { meter.tick(); if (faderStyle == 1) vol.knob.repaint(); }   // the bolt fader is animated

    void refresh()
    {
        const auto name = proc.getSampleName (slot);
        const bool osc = proc.getReal (kf::layerIdx (slot, kf::LP_SRC)) > 0.5f;
        sampleBtn.setButtonText (osc ? juce::String ("Oscillator") : (name.isEmpty() ? juce::String ("Click or drop a sample") : name));
        rebuildFolderBox();
    }

    void rebuildFolderBox()
    {
        subs.clear();
        const auto main = proc.getMainFolder();

        if (main.isDirectory())
        {
            juce::Array<juce::File> d;
            main.findChildFiles (d, juce::File::findDirectories, false);
            std::sort (d.begin(), d.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName() < b.getFileName(); });
            for (const auto& f : d) subs.push_back (f);
        }

        const auto& list = proc.getLayerFolders (slot);
        folderBtn.setButtonText (list.empty() ? juce::String ("All folders")
                                              : (list.size() == 1 ? list.front().getFileName() : juce::String ((int) list.size()) + " folders"));
    }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (selected ? panel2.brighter (0.08f) : panel);
        g.fillRoundedRectangle (b, 9.0f);

        if (selected)
        {
            g.setColour (accent.withAlpha (0.9f));
            g.drawRoundedRectangle (b, 9.0f, 1.5f);
        }

        const float cy = (float) sampleBtn.getBounds().getCentreY();
        g.setColour (accent);
        g.fillEllipse (11.0f, cy - 11.0f, 22.0f, 22.0f);
        g.setColour (bg);
        g.setFont (juce::Font (13.0f, juce::Font::bold));
        g.drawText (juce::String (slot + 1), juce::Rectangle<int> (11, (int) cy - 11, 22, 22), juce::Justification::centred);
    }

    void resized() override
    {
        // narrow strips (a row of strips along the bottom in some themes): everything is stacked
        const bool compact = getWidth() < 300;

        if (compact != compactMode)
        {
            compactMode = compact;
            vol.knob.setTextBoxStyle (compact ? juce::Slider::TextBoxBelow : juce::Slider::TextBoxRight, false, 66, compact ? 14 : 18);
        }

        auto r = getLocalBounds().reduced (compact ? 7 : 8, 6);

        if (compact)
        {
            const int used = 24 + 22 + 22 + 22 + 6 + 34;
            const int gap = std::max (2, std::min (6, (r.getHeight() - used) / 5));

            auto a = r.removeFromTop (24);
            a.removeFromLeft (28);
            sampleBtn.setBounds (a);
            r.removeFromTop (gap);

            auto b = r.removeFromTop (22);
            const int bw = (b.getWidth() - 6) / 3;
            diceBtn.setBounds (b.removeFromLeft (bw)); b.removeFromLeft (3);
            muteBtn.setBounds (b.removeFromLeft (bw)); b.removeFromLeft (3);
            soloBtn.setBounds (b);
            r.removeFromTop (gap);

            auto c = r.removeFromTop (22);
            const int cw = (c.getWidth() - 9) / 4;
            lockBtn.setBounds (c.removeFromLeft (cw)); c.removeFromLeft (3);
            invBtn.setBounds (c.removeFromLeft (cw));  c.removeFromLeft (3);
            keyBtn.setBounds (c.removeFromLeft (cw));  c.removeFromLeft (3);
            initBtn.setBounds (c);
            r.removeFromTop (gap);

            folderBtn.setBounds (r.removeFromTop (22));
            r.removeFromTop (gap);

            meter.setBounds (r.removeFromTop (6));
            r.removeFromTop (gap);
            vol.setBounds (r);
            return;
        }

        const int gapY = std::max (4, (r.getHeight() - 26 - 22 - 20) / 2);

        auto a = r.removeFromTop (26);
        a.removeFromLeft (30);
        soloBtn.setBounds (a.removeFromRight (28));  a.removeFromRight (3);
        muteBtn.setBounds (a.removeFromRight (28));  a.removeFromRight (3);
        diceBtn.setBounds (a.removeFromRight (38));  a.removeFromRight (4);
        sampleBtn.setBounds (a);

        r.removeFromTop (gapY);
        auto b2 = r.removeFromTop (22);
        initBtn.setBounds (b2.removeFromRight (38));  b2.removeFromRight (3);
        lockBtn.setBounds (b2.removeFromRight (42));  b2.removeFromRight (3);
        invBtn.setBounds (b2.removeFromRight (34));   b2.removeFromRight (3);
        keyBtn.setBounds (b2.removeFromRight (36));   b2.removeFromRight (4);
        folderBtn.setBounds (b2);

        r.removeFromTop (gapY);
        auto c = r.removeFromTop (20);
        meter.setBounds (c.removeFromRight (54).withSizeKeepingCentre (54, 6));
        c.removeFromRight (8);
        vol.setBounds (c);
    }

    void mouseDown (const juce::MouseEvent&) override { if (onSelect) onSelect (slot); }

    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }

    void filesDropped (const juce::StringArray& files, int, int) override
    {
        if (files.size() > 0)
        {
            proc.loadSample (slot, juce::File (files[0]));
            refresh();
            if (onReload) onReload (slot); else if (onSelect) onSelect (slot);
        }
    }

private:
    void chooseSample()
    {
        chooser = std::make_shared<juce::FileChooser> ("Choose a sample", proc.getMainFolder(), "*.wav;*.aif;*.aiff;*.flac");
        juce::Component::SafePointer<LayerStrip> safe (this);

        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe, c = chooser] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (safe != nullptr && f.existsAsFile())
                                  {
                                      safe->proc.loadSample (safe->slot, f);
                                      safe->refresh();
                                  }
                              });
    }

    void disarmInit()
    {
        confirmInit = false;
        initBtn.setButtonText ("Init");
    }

    // this layer's favourite folders: random samples come from any of them
    void showFolderMenu()
    {
        rebuildFolderBox();   // pick up sub-folders that appeared since the last refresh
        const auto& list = proc.getLayerFolders (slot);
        auto contains = [&list] (const juce::File& f) { for (const auto& x : list) if (x == f) return true; return false; };

        juce::PopupMenu m;
        m.addSectionHeader ("Folders this layer takes random samples from");
        m.addItem (1, "All of the main folder", true, list.empty());

        for (size_t i = 0; i < subs.size(); ++i)
            m.addItem (10 + (int) i, subs[i].getFileName(), true, contains (subs[i]));

        bool any = false;
        for (size_t i = 0; i < list.size(); ++i)
        {
            bool isSub = false;
            for (const auto& sf : subs) if (sf == list[i]) isSub = true;
            if (isSub) continue;
            if (! any) { m.addSeparator(); any = true; }
            m.addItem (200 + (int) i, list[i].getFileName() + "   (click to remove)", true, true);
        }

        m.addSeparator();
        m.addItem (2, "Add another folder...");

        if (! list.empty())
        {
            juce::PopupMenu pick;
            for (size_t i = 0; i < list.size(); ++i) pick.addItem (300 + (int) i, list[i].getFileName());
            m.addSubMenu ("Load a random sample from", pick);
            m.addItem (3, "Clear the list");
        }

        juce::Component::SafePointer<LayerStrip> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&folderBtn), [safe] (int id)
        {
            if (safe == nullptr || id <= 0) return;
            auto& p = safe->proc;
            const int slot_ = safe->slot;
            const auto current = p.getLayerFolders (slot_);   // copy: the list changes below

            if (id == 1 || id == 3)
            {
                p.clearLayerFolders (slot_);
            }
            else if (id == 2)
            {
                safe->chooser = std::make_shared<juce::FileChooser> ("Add a folder to this layer", p.getMainFolder());
                safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                            [safe, c = safe->chooser] (const juce::FileChooser& fc)
                                            {
                                                if (safe == nullptr) return;
                                                const auto f = fc.getResult();
                                                if (f.isDirectory()) safe->proc.addLayerFolder (safe->slot, f);
                                                safe->rebuildFolderBox();
                                            });
            }
            else if (id >= 10 && id < 200 && (size_t) (id - 10) < safe->subs.size())
            {
                const auto f = safe->subs[(size_t) (id - 10)];
                int found = -1;
                for (size_t i = 0; i < current.size(); ++i) if (current[i] == f) found = (int) i;
                if (found >= 0) p.removeLayerFolder (slot_, found); else p.addLayerFolder (slot_, f);
            }
            else if (id >= 200 && id < 300) p.removeLayerFolder (slot_, id - 200);
            else if (id >= 300 && (size_t) (id - 300) < current.size())
            {
                p.loadRandomFrom (slot_, current[(size_t) (id - 300)]);
                safe->refresh();
            }

            safe->rebuildFolderBox();
        });
    }

    KickForgeAudioProcessor& proc;
    int slot;
    juce::Colour accent;
    bool selected = false;

    juce::TextButton sampleBtn, diceBtn, initBtn;
    PToggle muteBtn, soloBtn, lockBtn, invBtn, keyBtn;
    PKnob vol;
    juce::TextButton folderBtn;
    bool confirmInit = false, compactMode = false;
    LevelMeter meter;
    std::vector<juce::File> subs;
    std::shared_ptr<juce::FileChooser> chooser;
};

class MasterStrip : public juce::Component, public DragHoverSwitch
{
public:
    std::function<void()> onSelect;
    bool selected = false;

    explicit MasterStrip (KickForgeAudioProcessor& p)
        : proc (p), glideMode (p, kf::globIdx (kf::GP_GLIDE_MODE)),
          glideTime (p, kf::globIdx (kf::GP_GLIDE_MS), "", layerColour (6), true),
          subCut (p, kf::globIdx (kf::GP_SUBCUT), "", layerColour (6), true),
          gate (p, kf::globIdx (kf::GP_GATE), "Gate", layerColour (6)),
          lockFx (p, kf::globIdx (kf::GP_LOCKFX), "Lock FX", layerColour (6)),
          gateRel (p, kf::globIdx (kf::GP_GATE_REL), "", layerColour (6), true)
    {
        addMouseListener (this, true);
        onHover = [this] { if (onSelect) onSelect(); };
        slider.isFader = true;

        slider.setSliderStyle (juce::Slider::LinearHorizontal);
        slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 18);
        slider.setTextValueSuffix (" dB");
        slider.accent = layerColour (6);
        addAndMakeVisible (slider);
        att = std::make_unique<SliderAtt> (proc.apvts, "out", slider);

        meter.accent = layerColour (6);
        meter.source = [this] { return proc.getLevel (kNumSlots); };
        addAndMakeVisible (meter);

        addAndMakeVisible (glideMode);
        addAndMakeVisible (glideTime);
        addAndMakeVisible (subCut);
        addAndMakeVisible (gate);
        addAndMakeVisible (lockFx);
        addAndMakeVisible (gateRel);
    }

    void tick() { meter.tick(); if (faderStyle == 1) slider.repaint(); }
    void setSelected (bool s) { selected = s; repaint(); }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (selected ? panel2.brighter (0.08f) : panel);
        g.fillRoundedRectangle (b, 9.0f);

        if (selected)
        {
            g.setColour (layerColour (6).withAlpha (0.9f));
            g.drawRoundedRectangle (b, 9.0f, 1.5f);
        }

        g.setColour (textHi);
        g.setFont (juce::Font (14.0f, juce::Font::bold));
        g.drawText ("Master", 14, 6, 120, 20, juce::Justification::centredLeft);
        g.setColour (textLo);
        g.setFont (11.0f);

        if (compactMode)
        {
            g.drawText ("Glide", glideCap, juce::Justification::centredLeft);
            g.drawText ("Sub cut", subCap, juce::Justification::centredLeft);
            return;
        }

        g.drawText ("Note glide / portamento", capX, 6, 200, 12, juce::Justification::centredLeft);
        g.drawText ("Sub cut (sample layers that use it)", capX, 44, 200, 12, juce::Justification::centredLeft);
    }

    void resized() override
    {
        // narrow master strip (in a row along the bottom): everything is stacked
        const bool compact = getWidth() < 330;

        if (compact != compactMode)
        {
            compactMode = compact;
            slider.setTextBoxStyle (compact ? juce::Slider::TextBoxBelow : juce::Slider::TextBoxRight, false, 62, compact ? 14 : 18);
        }

        auto r = getLocalBounds().reduced (10, 6);

        if (compact)
        {
            auto top = r.removeFromTop (18);
            meter.setBounds (top.removeFromRight (70).withSizeKeepingCentre (70, 6));
            r.removeFromTop (3);

            auto gateRow = r.removeFromTop (22);
            gate.setBounds (gateRow.removeFromLeft (46));     gateRow.removeFromLeft (4);
            lockFx.setBounds (gateRow.removeFromRight (62));  gateRow.removeFromRight (4);
            gateRel.setBounds (gateRow);
            r.removeFromTop (3);

            auto glideRow = r.removeFromTop (22);
            glideCap = glideRow.removeFromLeft (34);
            glideMode.setBounds (glideRow.removeFromLeft (76));  glideRow.removeFromLeft (4);
            glideTime.setBounds (glideRow);
            r.removeFromTop (3);

            auto subRow = r.removeFromTop (22);
            subCap = subRow.removeFromLeft (44);
            subCut.setBounds (subRow);
            r.removeFromTop (3);

            slider.setBounds (r);
            return;
        }

        auto right = r.removeFromRight (190);
        r.removeFromRight (8);
        capX = right.getX();

        meter.setBounds (r.removeFromTop (20).removeFromRight (70).withSizeKeepingCentre (70, 6));
        slider.setBounds (r.removeFromBottom (24));
        r.removeFromBottom (2);
        auto mid = r.removeFromBottom (22);   // gate (stops all layers when the note is released), its release time, lock master effects
        gate.setBounds (mid.removeFromLeft (46));  mid.removeFromLeft (4);
        lockFx.setBounds (mid.removeFromRight (62)); mid.removeFromRight (4);
        gateRel.setBounds (mid);

        right.removeFromTop (14);
        auto row1 = right.removeFromTop (24);
        glideMode.setBounds (row1.removeFromLeft (80));
        row1.removeFromLeft (6);
        glideTime.setBounds (row1);
        right.removeFromTop (16);
        subCut.setBounds (right.removeFromTop (24));
    }

    void mouseDown (const juce::MouseEvent&) override { if (onSelect) onSelect(); }

private:
    KickForgeAudioProcessor& proc;
    PCombo glideMode;
    PKnob glideTime, subCut;
    PToggle gate, lockFx;
    PKnob gateRel;
    KnobSlider slider;
    LevelMeter meter;
    std::unique_ptr<SliderAtt> att;
    int capX = 0;
    bool compactMode = false;
    juce::Rectangle<int> glideCap, subCap;
};

} // namespace ui
