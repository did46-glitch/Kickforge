#pragma once

#include "PluginProcessor.h"
#include "ModPanel.h"
#include "MatrixPanel.h"
#include "Viz.h"
#include <memory>
#include <vector>

// Everything you see in the plugin window. It lives in its own component so that a theme change
// can simply build a fresh one that uses the new colours.
class KickForgeBody : public juce::Component,
                      public juce::DragAndDropContainer,
                      private juce::Timer
{
public:
    KickForgeBody (KickForgeAudioProcessor&, int startLayer, int startTab, std::function<void()> themeChanged);
    ~KickForgeBody() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    int getSelectedLayer() const { return selLayer; }
    int getTab() const { return tab; }

private:
    void timerCallback() override;
    void selectLayer (int i, bool force = false);
    void selectMaster();
    void setRackScope (int s);
    void showTab (int t);
    void refreshAll();
    void stepPreset (int dir);
    void showPresetMenu();
    void showRandMenu();
    void drawLogo (juce::Graphics& g);
    void disarmInit();

    // layout: the classic arrangement, or the tree of the active theme
    void classicLayout();
    void treeLayout (const kf::LayoutNode& root);
    void layoutHeader (juce::Rectangle<int> area);
    void placeTabButtons (juce::Rectangle<int> bar, const std::vector<int>& which);
    void applyTabVisibility();

    struct PanelSlot { juce::Rectangle<int> r; bool placed = false, inTabs = false; };
    PanelSlot panelSlot[3];                 // layer, modulation, matrix
    bool tabButtonShown[3] = { true, true, true };
    bool rackPlaced = false, classicMode = true;

    KickForgeAudioProcessor& proc;
    std::function<void()> onThemeChanged;
    ui::KickLnF lnf;

    std::vector<std::unique_ptr<ui::LayerStrip>> strips;
    ui::MasterStrip master;
    ui::VisualizerComponent viz;
    ui::LayerPanel layerPanel;
    ui::ModPanel modPanel;
    ui::MatrixPanel matrixPanel;
    std::unique_ptr<ui::FxRack> rack;
    ui::DragKickArea dragArea;

    juce::TextButton prevBtn { "<" }, nextBtn { ">" }, presetBtn { "Init" }, saveBtn { "Save" }, initBtn { "Init" },
                     folderBtn { "Main folder" }, randBtn { "Randomise" }, optBtn { "..." }, fullRandBtn { "Full random" },
                     playBtn { "Play" }, exportBtn { "Export WAV" }, undoBtn { "Undo" }, redoBtn { "Redo" };
    ui::TabButton tabLayer { "Layer" }, tabMod { "Modulation" }, tabMatrix { "Matrix" };
    std::shared_ptr<juce::FileChooser> chooser;
    juce::Rectangle<int> logoArea;
    juce::String shownName;
    float phase = 0.0f;
    float lastPlayhead = -1.0f;
    int selLayer = 0, tab = 0, rackScope = -1, layerShown = -1;
    bool confirmInit = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KickForgeBody)
};

class KickForgeAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    explicit KickForgeAudioProcessorEditor (KickForgeAudioProcessor&);
    ~KickForgeAudioProcessorEditor() override;

    void resized() override;

private:
    void rebuild();

    KickForgeAudioProcessor& proc;
    std::unique_ptr<KickForgeBody> body;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KickForgeAudioProcessorEditor)
};
