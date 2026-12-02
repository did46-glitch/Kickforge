#include "PluginEditor.h"

KickForgeBody::KickForgeBody (KickForgeAudioProcessor& p, int startLayer, int startTab, std::function<void()> themeChanged)
    : proc (p), onThemeChanged (std::move (themeChanged)), master (p), viz (p), layerPanel (p), modPanel (p), matrixPanel (p), dragArea (p)
{
    setLookAndFeel (&lnf);

    for (int i = 0; i < kNumSlots; ++i)
    {
        auto s = std::make_unique<ui::LayerStrip> (proc, i);
        s->onSelect = [this] (int idx) { selectLayer (idx); };
        s->onReload = [this] (int idx) { selectLayer (idx, true); };
        addAndMakeVisible (*s);
        strips.push_back (std::move (s));
    }

    master.onSelect = [this] { selectMaster(); };
    addAndMakeVisible (master);
    addAndMakeVisible (viz);
    addAndMakeVisible (layerPanel);
    addAndMakeVisible (modPanel);
    addAndMakeVisible (matrixPanel);
    addAndMakeVisible (dragArea);

    layerPanel.onDrawCurve = [this] (int m) { modPanel.selectSource (m); showTab (1); };

    for (auto* b : { &prevBtn, &nextBtn, &presetBtn, &saveBtn, &initBtn, &folderBtn, &randBtn, &optBtn, &fullRandBtn, &playBtn, &exportBtn,
                     &undoBtn, &redoBtn, (juce::TextButton*) &tabLayer, (juce::TextButton*) &tabMod, (juce::TextButton*) &tabMatrix })
        addAndMakeVisible (*b);

    for (auto* t : { (juce::TextButton*) &tabLayer, (juce::TextButton*) &tabMod, (juce::TextButton*) &tabMatrix })
    {
        t->setClickingTogglesState (true);
        t->setRadioGroupId (7701);
        t->setColour (juce::TextButton::buttonOnColourId, ui::ember);
    }

    tabLayer.onClick = [this] { showTab (0); };
    tabMod.onClick = [this] { showTab (1); };
    tabMatrix.onClick = [this] { showTab (2); };

    // dragging a modulator over a tab for a moment switches to it, so the knob you want can be reached in the same drag
    tabLayer.onHover = [this] { showTab (0); };
    tabMod.onHover = [this] { showTab (1); };
    tabMatrix.onHover = [this] { showTab (2); };

    undoBtn.onClick = [this] { if (proc.undo()) refreshAll(); };
    redoBtn.onClick = [this] { if (proc.redo()) refreshAll(); };
    setWantsKeyboardFocus (true);
    prevBtn.onClick = [this] { stepPreset (-1); };
    nextBtn.onClick = [this] { stepPreset (1); };
    presetBtn.onClick = [this] { showPresetMenu(); };
    saveBtn.onClick = [this] { showPresetMenu(); };
    initBtn.onClick = [this]
    {
        if (! confirmInit)   // the first click arms the button, the second one resets the patch
        {
            confirmInit = true;
            initBtn.setButtonText ("Sure?");
            juce::Component::SafePointer<KickForgeBody> sp (this);
            juce::Timer::callAfterDelay (2500, [sp] { if (sp != nullptr) sp->disarmInit(); });
            return;
        }

        disarmInit();
        proc.initPatch();
        refreshAll();
    };
    optBtn.onClick = [this] { showRandMenu(); };

    juce::Component::SafePointer<KickForgeBody> safe (this);

    folderBtn.onClick = [this, safe]
    {
        chooser = std::make_shared<juce::FileChooser> ("Choose your main kick sample folder", proc.getMainFolder());

        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [safe, c = chooser] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (safe != nullptr && f.isDirectory())
                                  {
                                      safe->proc.setMainFolder (f);
                                      safe->refreshAll();
                                  }
                              });
    };

    randBtn.onClick = [this] { proc.randomiseAll (true); refreshAll(); };
    fullRandBtn.onClick = [this] { proc.randomiseAll (false); refreshAll(); };
    playBtn.onClick = [this] { proc.triggerPreview(); };

    exportBtn.onClick = [this, safe]
    {
        chooser = std::make_shared<juce::FileChooser> ("Save kick as WAV",
                                                       juce::File::getSpecialLocation (juce::File::userDesktopDirectory)
                                                           .getChildFile ("KickForge_kick.wav"),
                                                       "*.wav");

        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                                  | juce::FileBrowserComponent::warnAboutOverwriting,
                              [safe, c = chooser] (const juce::FileChooser& fc)
                              {
                                  const auto f = fc.getResult();
                                  if (safe != nullptr && f != juce::File())
                                      safe->proc.exportKick (f.withFileExtension ("wav"));
                              });
    };

    selectLayer (juce::jlimit (0, kNumSlots - 1, startLayer));
    showTab (juce::jlimit (0, 2, startTab));

    proc.renderPreview();
    startTimerHz (30);
}

KickForgeBody::~KickForgeBody()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void KickForgeBody::showTab (int t)
{
    tab = juce::jlimit (0, 2, t);
    applyTabVisibility();
}

// which panels are shown follows from the layout (panelSlot) and the selected tab
void KickForgeBody::applyTabVisibility()
{
    juce::Component* panels[3] = { &layerPanel, &modPanel, &matrixPanel };
    ui::TabButton* buttons[3] = { &tabLayer, &tabMod, &tabMatrix };

    for (int p = 0; p < 3; ++p)
    {
        const auto& s = panelSlot[p];
        if (s.placed) panels[p]->setBounds (s.r);
        panels[p]->setVisible (s.placed && (! s.inTabs || tab == p));
        buttons[p]->setVisible (tabButtonShown[p]);
        buttons[p]->setToggleState (tab == p, juce::dontSendNotification);
    }

    if (rack != nullptr) rack->setVisible (rackPlaced && ! (classicMode && tab == 2));   // classic: the matrix also covers the rack
}

void KickForgeBody::selectLayer (int i, bool force)
{
    selLayer = i;
    for (int k = 0; k < (int) strips.size(); ++k) strips[(size_t) k]->setSelected (k == i);
    master.setSelected (false);

    // a click on a button of the layer that is already open must not rebuild the panels under the mouse
    if (! force && layerShown == i && rackScope == i) return;

    layerShown = i;
    layerPanel.setLayer (i);
    setRackScope (i);
}

void KickForgeBody::selectMaster()
{
    for (auto& s : strips) s->setSelected (false);
    master.setSelected (true);
    if (rackScope == kNumSlots) return;
    setRackScope (kNumSlots);
}

void KickForgeBody::setRackScope (int s)
{
    rackScope = s;
    rack.reset();
    rack = std::make_unique<ui::FxRack> (proc, s);
    addAndMakeVisible (*rack);
    resized();
}

void KickForgeBody::refreshAll()
{
    for (auto& s : strips) s->refresh();
    layerShown = selLayer;
    layerPanel.setLayer (selLayer);
    setRackScope (master.selected ? kNumSlots : selLayer);
    shownName = {};
}

void KickForgeBody::stepPreset (int dir)
{
    const auto files = proc.listPresets (false);
    if (files.empty()) return;

    int cur = -1;
    for (size_t i = 0; i < files.size(); ++i)
        if (files[i].getFileNameWithoutExtension() == proc.getPatchName()) cur = (int) i;

    const int n = (int) files.size();
    const int next = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;

    if (proc.loadPatch (files[(size_t) next])) refreshAll();
}

void KickForgeBody::showPresetMenu()
{
    const auto files = proc.listPresets (false);
    juce::PopupMenu m;
    m.addItem (1, "Save patch as...");
    m.addItem (3, "Open the preset folder");
    m.addItem (4, "Choose another preset folder...");
    m.addItem (480, "Open the theme folder");

    // themes: the built-in ones and every .kftheme file in the theme folder
    auto& library = ui::ThemeLibrary::get();
    library.reload (proc.getThemeFolder());
    std::vector<juce::String> themeNames;
    juce::PopupMenu themes;

    for (const auto& t : library.all())
    {
        themeNames.push_back (t.name);
        themes.addItem (500 + (int) themeNames.size() - 1, t.name, true, t.name.equalsIgnoreCase (ui::activeThemeName()));
    }

    themes.addSeparator();
    themes.addItem (480, "Open the theme folder");
    themes.addItem (481, "Reload themes");
    for (const auto& bad : library.getProblems()) themes.addItem (1, "Could not read: " + bad, false, false);
    m.addSubMenu ("Theme", themes);

    m.addSeparator();
    for (size_t i = 0; i < files.size(); ++i)
        m.addItem (1000 + (int) i, files[i].getFileNameWithoutExtension(), true, files[i].getFileNameWithoutExtension() == proc.getPatchName());
    if (files.empty()) m.addItem (2, "(no saved patches yet)", false, false);

    juce::Component::SafePointer<KickForgeBody> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&presetBtn), [safe, files, themeNames] (int r)
    {
        if (safe == nullptr || r <= 0) return;

        if (r == 1)
        {
            auto content = std::make_unique<ui::NameInput> ("Patch name", [safe] (const juce::String& n)
            {
                if (safe != nullptr) { safe->proc.savePatch (n); safe->shownName = {}; }
            });
            juce::CallOutBox::launchAsynchronously (std::move (content), safe->presetBtn.getScreenBounds(), nullptr);
        }
        else if (r == 3)
        {
            auto d = safe->proc.getPresetBase();
            d.createDirectory();
            d.revealToUser();
        }
        else if (r == 4)
        {
            safe->chooser = std::make_shared<juce::FileChooser> ("Choose the folder for your presets", safe->proc.getPresetBase());
            safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                        [safe, c = safe->chooser] (const juce::FileChooser& fc)
                                        {
                                            const auto f = fc.getResult();
                                            if (safe != nullptr && f.isDirectory()) { safe->proc.setPresetBase (f); safe->shownName = {}; }
                                        });
        }
        else if (r == 480)
        {
            auto d = safe->proc.getThemeFolder();
            d.createDirectory();
            d.revealToUser();
        }
        else if (r == 481)
        {
            if (safe->onThemeChanged) safe->onThemeChanged();   // building the window again reads the folder again
        }
        else if (r >= 500 && (size_t) (r - 500) < themeNames.size())
        {
            safe->proc.setThemeName (themeNames[(size_t) (r - 500)]);
            if (safe->onThemeChanged) safe->onThemeChanged();
        }
        else if (r >= 1000 && (size_t) (r - 1000) < files.size())
        {
            if (safe->proc.loadPatch (files[(size_t) (r - 1000)])) safe->refreshAll();
        }
    });
}

void KickForgeBody::disarmInit()
{
    confirmInit = false;
    initBtn.setButtonText ("Init");
}

bool KickForgeBody::keyPressed (const juce::KeyPress& k)
{
    const int cmd = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier;

    if (k == juce::KeyPress ('z', cmd, 0))
    {
        if (proc.undo()) refreshAll();
        return true;
    }

    if (k == juce::KeyPress ('y', cmd, 0) || k == juce::KeyPress ('z', cmd | shift, 0))
    {
        if (proc.redo()) refreshAll();
        return true;
    }

    return false;
}

void KickForgeBody::showRandMenu()
{
    auto& o = proc.randOpts;
    juce::PopupMenu m, amount, range;

    m.addSectionHeader ("Randomise these (locked layers are always kept)");
    m.addItem (1, "Samples", true, o.samples);
    m.addItem (2, "Sample start / end", true, o.startEnd);
    m.addItem (3, "Pitch", true, o.pitch);
    m.addItem (4, "Effect settings", true, o.fx);
    m.addItem (5, "Modulator shapes (only used ones)", true, o.shapes);
    m.addItem (6, "Modulation amounts", true, o.routes);

    for (int a : { 10, 25, 50, 75, 100 }) amount.addItem (100 + a, juce::String (a) + " %", true, juce::roundToInt (o.amount * 100.0f) == a);
    for (int r : { 1, 2, 3, 5, 12 }) range.addItem (200 + r, "+/- " + juce::String (r) + " semitones", true, juce::roundToInt (o.pitchRange) == r);
    m.addSeparator();
    m.addSubMenu ("Amount for effects / modulation", amount);
    m.addSubMenu ("Pitch range", range);

    juce::Component::SafePointer<KickForgeBody> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&optBtn), [safe] (int r)
    {
        if (safe == nullptr || r <= 0) return;
        auto& op = safe->proc.randOpts;
        if (r == 1) op.samples = ! op.samples;
        else if (r == 2) op.startEnd = ! op.startEnd;
        else if (r == 3) op.pitch = ! op.pitch;
        else if (r == 4) op.fx = ! op.fx;
        else if (r == 5) op.shapes = ! op.shapes;
        else if (r == 6) op.routes = ! op.routes;
        else if (r >= 100 && r < 200) op.amount = (float) (r - 100) / 100.0f;
        else if (r >= 200 && r < 300) op.pitchRange = (float) (r - 200);
    });
}

void KickForgeBody::timerCallback()
{
    phase += 1.0f / 30.0f;
    repaint (logoArea);

    bool rendered = false;
    if (proc.previewNeedsUpdate())
    {
        proc.renderPreview();
        rendered = true;
    }

    const float ph = proc.getPlayheadSeconds();
    if (rendered || ph >= 0.0f || lastPlayhead >= 0.0f) viz.repaint();
    lastPlayhead = ph;

    layerPanel.tick();
    modPanel.tick();
    matrixPanel.tick();
    for (auto& s : strips) s->tick();
    master.tick();

    undoBtn.setEnabled (proc.canUndo());
    redoBtn.setEnabled (proc.canRedo());

    if (proc.getPatchName() != shownName)
    {
        shownName = proc.getPatchName();
        presetBtn.setButtonText (shownName);
    }
}

void KickForgeBody::drawLogo (juce::Graphics& g)
{
    const float lvl = juce::jlimit (0.0f, 1.0f, proc.getLevel (kNumSlots));
    const float flick = 0.88f + 0.10f * std::sin (phase * 9.0f) + 0.06f * std::sin (phase * 23.0f) + 0.15f * lvl;

    juce::ColourGradient glow (ui::ember.withAlpha (0.16f + 0.18f * lvl), 36.0f, 34.0f, ui::ember.withAlpha (0.0f), 190.0f, 34.0f, true);
    g.setGradientFill (glow);
    g.fillRect (juce::Rectangle<int> (0, 10, logoArea.getWidth(), logoArea.getHeight()));

    for (int i = 0; i < 14; ++i)
    {
        const float life = std::fmod (phase * (0.22f + 0.07f * (float) (i % 3)) + (float) i * 0.618f, 1.0f);
        const float x = 26.0f + std::fmod ((float) i * 43.0f, 190.0f) + std::sin (phase * 1.7f + (float) i) * 6.0f;
        const float y = 54.0f - life * 48.0f;
        g.setColour (ui::ember.withAlpha ((1.0f - life) * (0.20f + 0.6f * lvl)));
        g.fillEllipse (x, y, 2.6f, 2.6f);
    }

    if (ui::logoStyle == 1)   // thunderbolt: a glowing bolt with little arcs that jump around it
    {
        juce::Path bolt;
        bolt.startNewSubPath (4.0f, -14.0f);
        bolt.lineTo (-7.0f, 3.0f);
        bolt.lineTo (-1.0f, 3.0f);
        bolt.lineTo (-5.0f, 15.0f);
        bolt.lineTo (8.0f, -3.5f);
        bolt.lineTo (1.5f, -3.5f);
        bolt.closeSubPath();
        const auto tf = juce::AffineTransform::translation (30.0f, 26.0f);

        g.setColour (ui::hot.withAlpha (0.16f * flick));
        g.strokePath (bolt, juce::PathStrokeType (8.0f), tf);
        g.setColour (ui::hot.withAlpha (0.30f * flick));
        g.strokePath (bolt, juce::PathStrokeType (4.0f), tf);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white, 30.0f, 12.0f, ui::gold, 30.0f, 40.0f, false));
        g.fillPath (bolt, tf);

        juce::Random rnd ((juce::int64) (phase * 14.0f));   // the arcs change about 14 times a second
        for (int arc = 0; arc < 2; ++arc)
        {
            juce::Path p;
            const float side = arc == 0 ? -1.0f : 1.0f;
            float px = 30.0f + side * 4.0f, py = 12.0f + (float) arc * 4.0f;
            p.startNewSubPath (px, py);

            for (int k = 0; k < 6; ++k)
            {
                px += side * (2.0f + rnd.nextFloat() * 4.0f);
                py += 3.0f + rnd.nextFloat() * 3.0f;
                p.lineTo (px, py);
            }

            g.setColour (ui::hot.withAlpha ((0.25f + 0.5f * rnd.nextFloat()) * flick));
            g.strokePath (p, juce::PathStrokeType (1.0f));
        }
    }
    else
    {
        juce::Path flame;
        flame.startNewSubPath (0.0f, 12.0f);
        flame.cubicTo (-9.0f, 5.0f, -3.0f, -3.0f, 0.0f, -13.0f);
        flame.cubicTo (3.0f, -3.0f, 9.0f, 5.0f, 0.0f, 12.0f);
        flame.closeSubPath();
        const auto tf = juce::AffineTransform::scale (1.0f, flick).translated (30.0f, 26.0f);
        g.setGradientFill (juce::ColourGradient (ui::gold, 30.0f, 12.0f, ui::ember, 30.0f, 38.0f, false));
        g.fillPath (flame, tf);
    }

    g.setColour (ui::textHi);
    g.setFont (juce::Font (24.0f, juce::Font::bold));
    g.drawText ("KickForge", 50, 8, 170, 28, juce::Justification::centredLeft);
    g.setColour (ui::textLo);
    g.setFont (juce::Font (11.0f, juce::Font::plain));
    g.drawText ("by Bassr3alm", 52, 34, 140, 14, juce::Justification::centredLeft);

    // scrolling colour strip
    const juce::Rectangle<float> strip (52.0f, 52.0f, 168.0f, 3.0f);
    const float L = strip.getWidth();
    const float off = std::fmod (phase * (40.0f + 120.0f * lvl), L);

    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle (strip, 1.5f);
    g.reduceClipRegion (clip);

    for (int rep = -1; rep <= 1; ++rep)
    {
        const float x0 = strip.getX() + off + (float) rep * L;
        juce::ColourGradient grad (ui::layerColour (0), x0, 0.0f, ui::layerColour (0), x0 + L, 0.0f, false);
        for (int i = 1; i < 6; ++i) grad.addColour ((double) i / 6.0, ui::layerColour (i));
        g.setGradientFill (grad);
        g.fillRect (juce::Rectangle<float> (x0, strip.getY(), L, strip.getHeight()));
    }

    g.restoreState();
}

void KickForgeBody::paint (juce::Graphics& g)
{
    g.fillAll (ui::bg);

    juce::Graphics::ScopedSaveState save (g);
    g.setOrigin (logoArea.getX(), logoArea.getY() - 10);   // the logo is drawn as if the header started at y = 10
    drawLogo (g);
}

void KickForgeBody::resized()
{
    for (auto& ps : panelSlot) ps = PanelSlot();
    for (bool& b : tabButtonShown) b = false;
    rackPlaced = false;
    classicMode = ui::activeLayout == nullptr;

    if (classicMode) classicLayout();
    else treeLayout (*ui::activeLayout);

    applyTabVisibility();
}

void KickForgeBody::layoutHeader (juce::Rectangle<int> top)
{
    logoArea = top.removeFromLeft (236).withTrimmedLeft (-10);
    auto hdr = top.reduced (0, std::max (0, (top.getHeight() - 32) / 2));

    dragArea.setBounds (hdr.removeFromRight (150));  hdr.removeFromRight (6);
    exportBtn.setBounds (hdr.removeFromRight (76));  hdr.removeFromRight (4);
    playBtn.setBounds (hdr.removeFromRight (46));    hdr.removeFromRight (8);
    fullRandBtn.setBounds (hdr.removeFromRight (86)); hdr.removeFromRight (4);
    optBtn.setBounds (hdr.removeFromRight (28));     hdr.removeFromRight (2);
    randBtn.setBounds (hdr.removeFromRight (80));    hdr.removeFromRight (4);
    folderBtn.setBounds (hdr.removeFromRight (84));  hdr.removeFromRight (8);
    redoBtn.setBounds (hdr.removeFromRight (40));    hdr.removeFromRight (2);
    undoBtn.setBounds (hdr.removeFromRight (40));    hdr.removeFromRight (8);
    initBtn.setBounds (hdr.removeFromRight (42));    hdr.removeFromRight (4);
    saveBtn.setBounds (hdr.removeFromRight (46));    hdr.removeFromRight (4);
    nextBtn.setBounds (hdr.removeFromRight (26));
    prevBtn.setBounds (hdr.removeFromLeft (26));
    hdr.removeFromLeft (4);
    presetBtn.setBounds (hdr.withTrimmedRight (4));
}

void KickForgeBody::placeTabButtons (juce::Rectangle<int> bar, const std::vector<int>& which)
{
    ui::TabButton* buttons[3] = { &tabLayer, &tabMod, &tabMatrix };
    static const int widths[3] = { 90, 110, 90 };

    for (int p : which)
    {
        buttons[p]->setBounds (bar.removeFromLeft (widths[p]));
        bar.removeFromLeft (4);
        tabButtonShown[p] = true;
    }
}

// the arrangement used by the classic themes: strips and master on the left, visualizer, tabs and effect rack on the right
void KickForgeBody::classicLayout()
{
    auto r = getLocalBounds().reduced (10);
    layoutHeader (r.removeFromTop (54));
    r.removeFromTop (8);

    auto left = r.removeFromLeft (410);
    r.removeFromLeft (10);

    master.setBounds (left.removeFromBottom (84));
    master.setVisible (true);
    left.removeFromBottom (6);

    const int gap = 6;
    const int sh = (left.getHeight() - gap * (kNumSlots - 1)) / kNumSlots;
    for (auto& s : strips)
    {
        s->setBounds (left.removeFromTop (sh));
        s->setVisible (true);
        left.removeFromTop (gap);
    }

    viz.setBounds (r.removeFromTop (196));
    viz.setVisible (true);
    r.removeFromTop (8);

    placeTabButtons (r.removeFromTop (26), { 0, 1, 2 });
    r.removeFromTop (4);

    auto mid = r.removeFromTop (272);
    r.removeFromTop (8);
    panelSlot[0] = { mid, true, true };
    panelSlot[1] = { mid, true, true };
    panelSlot[2] = { mid.withBottom (r.getBottom()), true, true };   // the matrix is taller: it also covers the rack

    if (rack != nullptr) rack->setBounds (r);
    rackPlaced = true;
}

// the arrangement of a theme with its own layout tree (see THEMES.txt)
void KickForgeBody::treeLayout (const kf::LayoutNode& root)
{
    // Which parts the layout shows is collected first and applied once at the end. Hiding a strip and showing it
    // again while the mouse is pressed on one of its buttons (selecting a layer lays everything out again)
    // would cancel the click.
    bool stripsPlaced = false, masterPlaced = false, vizPlaced = false;

    std::vector<kf::Placed> placed;
    kf::solveLayout (root, { 0, 0, getWidth(), getHeight() }, placed);

    auto toRect = [] (const kf::LRect& q) { return juce::Rectangle<int> (q.x, q.y, q.w, q.h); };
    auto panelIndex = [] (const std::string& name) { return name == "layer" ? 0 : (name == "mod" ? 1 : (name == "matrix" ? 2 : -1)); };

    for (const auto& p : placed)
    {
        const auto& n = *p.node;
        const auto rect = toRect (p.r);

        if (n.type == "header")
        {
            layoutHeader (rect);
        }
        else if (n.type == "viz")
        {
            viz.setBounds (rect);
            vizPlaced = true;
        }
        else if (n.type == "fx")
        {
            if (rack != nullptr) rack->setBounds (rect);
            rackPlaced = true;
        }
        else if (n.type == "master")
        {
            master.setBounds (rect);
            masterPlaced = true;
        }
        else if (n.type == "strips")
        {
            kf::LRect m;
            const auto rects = kf::stripRects (n, p.r, kNumSlots, &m);

            for (size_t i = 0; i < strips.size() && i < rects.size(); ++i)
                strips[i]->setBounds (toRect (rects[i]));

            stripsPlaced = true;

            if (n.master)
            {
                master.setBounds (toRect (m));
                masterPlaced = true;
            }
        }
        else if (panelIndex (n.type) >= 0)
        {
            panelSlot[panelIndex (n.type)] = { rect, true, false };
        }
        else if (n.type == "tabs")
        {
            auto area = rect;
            juce::Rectangle<int> bar;

            if (n.bar == "bottom") { bar = area.removeFromBottom (26); area.removeFromBottom (4); }
            else                   { bar = area.removeFromTop (26);    area.removeFromTop (4); }

            std::vector<int> which;
            for (const auto& name : n.tabs) if (panelIndex (name) >= 0) which.push_back (panelIndex (name));

            placeTabButtons (bar, which);
            for (int idx : which) panelSlot[idx] = { area, true, true };
        }
    }

    // the selected tab has to be one this layout offers
    if (! panelSlot[tab].placed)
        for (int p = 0; p < 3; ++p)
            if (panelSlot[p].placed) { tab = p; break; }

    for (auto& s : strips) s->setVisible (stripsPlaced);   // no change while the layout stays the same
    master.setVisible (masterPlaced);
    viz.setVisible (vizPlaced);
}


//==============================================================================
KickForgeAudioProcessorEditor::KickForgeAudioProcessorEditor (KickForgeAudioProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setResizable (true, true);
    setResizeLimits (1180, 860, 1800, 1200);
    rebuild();
    setSize (1280, 900);
}

KickForgeAudioProcessorEditor::~KickForgeAudioProcessorEditor() = default;

void KickForgeAudioProcessorEditor::rebuild()
{
    const int layer = body != nullptr ? body->getSelectedLayer() : 0;
    const int tab = body != nullptr ? body->getTab() : 0;

    body.reset();

    auto& library = ui::ThemeLibrary::get();
    library.reload (proc.getThemeFolder());
    ui::applyTheme (library.find (proc.getThemeName()));

    juce::Component::SafePointer<KickForgeAudioProcessorEditor> safe (this);
    body = std::make_unique<KickForgeBody> (proc, layer, tab, [safe]
    {
        // build the new window after the menu callback has finished, never inside it
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->rebuild(); });
    });

    addAndMakeVisible (*body);
    body->toBack();   // behind the corner handle that stretches the window
    body->setBounds (getLocalBounds());
    repaint();
}

void KickForgeAudioProcessorEditor::resized()
{
    if (body != nullptr) body->setBounds (getLocalBounds());
}
