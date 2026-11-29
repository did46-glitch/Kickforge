#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "FxLib.h"
#include <array>
#include <atomic>
#include <memory>
#include <vector>

constexpr int kNumSlots = kf::kLayers;   // kick layers
constexpr int kNumScopes = kf::kScopes;  // 6 layers + master
constexpr int kSpecPts = 200;
constexpr int kAutoSlots = 64;       // generic host-automation slots that can be pointed at any knob

class AutoSlotParam;

struct KickSample
{
    juce::AudioBuffer<float> audio;
    double sampleRate = 44100.0;
    juce::String path;
};

// Offline render used by the visualiser
struct Preview
{
    double sr = 44100.0;
    int n = 0, shown = 0;
    float peak = 0.0f, drawPeak = 0.0f;
    std::vector<float> sum;
    std::array<std::vector<float>, kNumSlots> layer;
    std::array<bool, kNumSlots> present {}, audible {};
    std::array<float, kNumSlots> corr {};
    std::vector<float> specSum;
    std::array<std::vector<float>, kNumSlots> specLayer;
};

// Live effect instances of one rack (layer or master)
struct RackRt
{
    struct Item
    {
        int slotId = 0, type = 0;
        bool wasOn = false;
        std::unique_ptr<kf::FxBase> fx;
        float cacheN[kf::kSlotStride], real[kf::kSlotStride];
    };

    std::vector<Item> items;
};

struct RandOpts
{
    bool samples = true, startEnd = false, pitch = false, fx = false, shapes = false, routes = false;
    float amount = 0.3f, pitchRange = 3.0f;
};

class Engine;

class KickForgeAudioProcessor : public juce::AudioProcessor,
                                private juce::Timer
{
public:
    KickForgeAudioProcessor();
    ~KickForgeAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "KickForge"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //== parameters (everything lives in the store as normalised values)
    float getN (int idx) const { return store.v[(size_t) idx].load (std::memory_order_relaxed); }
    void setN (int idx, float n);
    const kf::PInfo* info (int idx) const { return kf::infoOf (store, idx); }
    float getReal (int idx) const;
    void setReal (int idx, float real);
    float defaultN (int idx) const;
    float getMacro (int i) const { return macroP[(size_t) i]->load(); }
    float readOutDb() const { return outP->load(); }

    //== samples and folders
    bool loadSample (int slot, const juce::File& file);
    void clearSample (int slot);
    std::shared_ptr<KickSample> getSample (int slot) const;
    juce::String getSampleName (int slot) const;
    int getSampleVersion (int slot) const { return sampleVersion[(size_t) slot].load(); }

    void setMainFolder (const juce::File& folder);
    juce::File getMainFolder() const { return mainFolder; }
    void setLayerFolder (int slot, const juce::File& folder);
    juce::File getLayerFolder (int slot) const { return layerFolders[(size_t) slot].empty() ? juce::File() : layerFolders[(size_t) slot].front(); }
    const std::vector<juce::File>& getLayerFolders (int slot) const { return layerFolders[(size_t) slot]; }
    void addLayerFolder (int slot, const juce::File& folder);
    void removeLayerFolder (int slot, int index);
    void clearLayerFolders (int slot) { layerFolders[(size_t) slot].clear(); ++store.version; }
    bool loadRandomFrom (int slot, const juce::File& folder);
    void requestRandomise (int what) { randFlags.fetch_or (1 << what); }   // 0 all, 1 full random, 2.. layer dice
    void handleRandomiseRequests();
    void randomiseLayer (int slot, bool useLayerFolder);
    void randomiseRack (int scope);
    void randomiseAll (bool useLayerFolders);
    RandOpts randOpts;

    //== effect racks
    struct SlotView { int id, type; };
    std::vector<SlotView> getRack (int scope) const;
    int addFx (int scope, int type, int pos = -1);
    void removeFx (int scope, int slotId);
    void moveFx (int scope, int fromPos, int toPos);
    void changeFxType (int scope, int slotId, int type);
    int duplicateFx (int scope, int slotId);
    void clearRack (int scope);
    int rackVersion (int scope) const { return rackVer[(size_t) scope].load(); }
    bool fetchLiveRack (int scope, std::shared_ptr<RackRt>& dst, int& ver) const;
    std::shared_ptr<RackRt> buildRack (int scope, double sr) const;
    void collectGarbage();
    bool loadIR (int scope, int slotId, const juce::File& file);
    juce::String getIRName (int scope, int slotId) const;
    std::shared_ptr<const kf::IRData> getIR (int scope, int slotId) const;
    void updateIrEdits();   // re-cuts the impulse response when its edit knobs moved (message thread)

    //== modulation
    int addRoute (int src, int target, int mode, float amount);
    void removeRoute (int r);
    bool retargetRoute (int r, int newSrc, int newTarget);
    std::vector<int> routesForTarget (int target) const;
    std::vector<int> routesForSource (int src) const;
    int firstFreeModulator() const;
    std::vector<kf::ShapePt> getShapePts (int m) const;
    void setShapePts (int m, std::vector<kf::ShapePt> pts);
    void shapePreset (int m, int preset);
    void smoothShape (int m);
    void copyShape (int m);
    bool pasteShape (int m);
    bool hasShapeClip() const;

    //== host automation: 64 generic slots, each can be pointed at any knob
    int getAutoSlotTarget (int slot) const { return autoTarget[(size_t) slot].load(); }
    int findAutoSlot (int paramIdx) const;
    juce::String getAutoSlotName (int slot) const;
    void assignAutoSlot (int slot, int paramIdx);
    void clearAutoSlot (int slot);
    void autoSlotMoved (int slot, float value);   // called when the host moves a slot
    void beginGesture (int paramIdx);
    void endGesture (int paramIdx);

    //== undo / redo of the whole patch (snapshots taken when an edit has settled)
    void undoTick (bool userBusy);
    bool undo();
    bool redo();
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }

    //== settings that belong to the user, not to a patch
    juce::String getThemeName() const { return themeName; }
    void setThemeName (const juce::String& n);
    juce::File getThemeFolder() const { return getPresetBase().getChildFile ("Themes"); }
    void setPresetBase (const juce::File& dir);
    juce::File getPresetBase() const;

    //== init and presets
    void initPatch (bool keepPerformanceControls = false);
    void initLayer (int layer);
    juce::File presetRoot (bool fxChains) const;
    std::vector<juce::File> listPresets (bool fxChains) const;
    bool savePatch (const juce::String& name);
    bool loadPatch (const juce::File& file);
    bool saveFxChain (int scope, const juce::String& name);
    bool loadFxChain (int scope, const juce::File& file);
    juce::String getPatchName() const { return patchName; }

    //== live info for the GUI
    float getLevel (int i) const { return levels[(size_t) i].load(); } // 0..5 layers, 6 master
    float getVoiceProgress (int slot) const { return progress[(size_t) slot].load(); }
    float getPlayheadSeconds() const { return playhead.load(); }
    double getBpm() const { return hostBpm.load(); }
    void triggerPreview() { previewRequested = true; }

    //== offline rendering
    bool exportKick (const juce::File& destination);
    bool previewNeedsUpdate() const;
    void renderPreview();
    const Preview& getPreview() const { return preview; }

    kf::Store store;
    juce::AudioProcessorValueTreeState apvts;

private:
    bool renderOffline (Engine& e, double sr, double maxSeconds, juce::AudioBuffer<float>& sum,
                        std::array<juce::AudioBuffer<float>, kNumSlots>* layers);
    juce::uint64 computeHash() const;
    juce::ValueTree toTree (bool forHost = false);
    void fromTree (const juce::ValueTree& t, bool fromHost = false, bool keepPerformanceControls = false);
    void applySnapshot (const juce::String& xml);
    void undoCapture();
    void loadSettings();
    void timerCallback() override;
    void applyIrEdit (int scope, int slotId);
    friend class AutoSlotParam;
    void rebuildLive (int scope);
    int findFreeSlot (int scope) const;
    void defaultAllParams();

    struct SlotCfg { int id, type; };
    std::array<std::vector<SlotCfg>, kNumScopes> cfg;
    mutable juce::CriticalSection cfgLock;

    std::array<std::shared_ptr<RackRt>, kNumScopes> liveRack;
    mutable juce::SpinLock liveLock;
    std::array<std::atomic<int>, kNumScopes> rackVer;
    std::array<std::array<std::shared_ptr<const kf::IRData>, kf::kMaxSlots>, kNumScopes> irs;
    std::vector<std::shared_ptr<RackRt>> graveyard;
    double graveyardTime = 0.0;

    std::array<std::shared_ptr<KickSample>, kNumSlots> samples;
    mutable juce::SpinLock sampleLock;
    std::array<std::atomic<int>, kNumSlots> sampleVersion;

    std::array<std::atomic<float>*, kf::kMacros> macroP {};
    std::atomic<float>* outP = nullptr;
    std::array<std::atomic<float>, kNumSlots + 1> levels;
    std::array<std::atomic<float>, kNumSlots> progress;
    std::atomic<float> playhead { -1.0f };
    std::atomic<double> hostBpm { 120.0 };
    std::atomic<bool> previewRequested { false };

    juce::AudioFormatManager formatManager;
    juce::File mainFolder;
    std::array<std::vector<juce::File>, kNumSlots> layerFolders;

    std::array<std::vector<kf::ShapePt>, kf::kMods> shapePts;
    mutable juce::CriticalSection shapeLock;

    struct IrApplied { float v[5] = { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f }; };
    std::array<std::array<std::shared_ptr<const kf::IRData>, kf::kMaxSlots>, kNumScopes> irRaw;
    std::array<std::array<IrApplied, kf::kMaxSlots>, kNumScopes> irApplied;

    std::array<AutoSlotParam*, kAutoSlots> autoParams {};
    std::array<std::atomic<int>, kAutoSlots> autoTarget;
    std::vector<short> autoOf;
    juce::String autoLabel[kAutoSlots];
    mutable juce::SpinLock autoLock;

    std::atomic<int> randFlags { 0 };
    std::atomic<int> autoVersion { 0 };
    std::array<juce::RangedAudioParameter*, kf::kMacros> macroParam {};
    std::unique_ptr<juce::PropertiesFile> settings;
    juce::String themeName { "Legacy" };

    std::vector<juce::String> undoStack, redoStack;
    juce::String undoCurrent;
    int undoSeenVersion = -1;
    bool undoDirty = false;
    double undoChangeMs = 0.0;
    juce::Random random;
    juce::String patchName { "Init" };
    double currentSampleRate = 44100.0;

    std::unique_ptr<Engine> liveEngine, previewEngine;
    Preview preview;
    juce::uint64 lastPreviewHash = 0;
    double lastPreviewMs = 0.0;
    int previewRackSig = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (KickForgeAudioProcessor)
};
