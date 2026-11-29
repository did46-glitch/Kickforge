#include "PluginProcessor.h"
#include "Engine.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

static juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "out", 1 }, "Output",
                                                             juce::NormalisableRange<float> (-24.0f, 6.0f, 0.1f), 0.0f));

    for (int i = 0; i < kf::kMacros; ++i)
        layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { "macro" + juce::String (i + 1), i < 4 ? 1 : 2 },
                                                                 "Macro " + juce::String (i + 1),
                                                                 juce::NormalisableRange<float> (0.0f, 1.0f, 0.001f), 0.0f));
    return layout;
}

// One of the 64 generic automation slots: the host sees "Auto 1: Layer 1 Level" and the like
class AutoSlotParam : public juce::AudioProcessorParameter
{
public:
    AutoSlotParam (KickForgeAudioProcessor& o, int i) : owner (o), slot (i) {}

    float getValue() const override { return value.load(); }
    void setValue (float v) override { value.store (v); owner.autoSlotMoved (slot, v); }
    float getDefaultValue() const override { return 0.0f; }
    juce::String getName (int maxLen) const override { const auto n = owner.getAutoSlotName (slot); return maxLen > 0 ? n.substring (0, maxLen) : n; }
    juce::String getLabel() const override { return {}; }
    float getValueForText (const juce::String& t) const override { return juce::jlimit (0.0f, 1.0f, t.getFloatValue()); }
    juce::String getText (float v, int) const override { return juce::String (v, 3); }
    void syncSilently (float v) { value.store (v); }

private:
    KickForgeAudioProcessor& owner;
    int slot;
    std::atomic<float> value { 0.0f };
};

KickForgeAudioProcessor::KickForgeAudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "KICKFORGE3", createLayout())
{
    formatManager.registerBasicFormats();

    outP = apvts.getRawParameterValue ("out");
    for (int i = 0; i < kf::kMacros; ++i)
    {
        macroP[(size_t) i] = apvts.getRawParameterValue ("macro" + juce::String (i + 1));
        macroParam[(size_t) i] = apvts.getParameter ("macro" + juce::String (i + 1));
    }

    autoOf.assign ((size_t) kf::kNumParams, (short) -1);

    for (int i = 0; i < kAutoSlots; ++i)
    {
        autoTarget[(size_t) i].store (-1);
        auto* ap = new AutoSlotParam (*this, i);
        addParameter (ap);
        autoParams[(size_t) i] = ap;
    }

    for (int m = 0; m < kf::kMods; ++m) setShapePts (m, kf::presetPoints (4));
    loadSettings();

    for (auto& a : sampleVersion) a.store (0);
    for (auto& a : levels) a.store (0.0f);
    for (auto& a : progress) a.store (-1.0f);
    for (auto& a : rackVer) a.store (0);
    for (int s = 0; s < kNumScopes; ++s) liveRack[(size_t) s] = buildRack (s, currentSampleRate);

    liveEngine = std::make_unique<Engine> (*this, true);
    previewEngine = std::make_unique<Engine> (*this, false);

    startTimerHz (15);
}

KickForgeAudioProcessor::~KickForgeAudioProcessor()
{
    stopTimer();
}

void KickForgeAudioProcessor::timerCallback()
{
    handleRandomiseRequests();
    updateIrEdits();
    undoTick (juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown());
}

void KickForgeAudioProcessor::setN (int idx, float n)
{
    if (idx < 0 || idx >= kf::kNumParams) return;

    const float v = kf::clamp01 (n);
    store.v[(size_t) idx].store (v, std::memory_order_relaxed);
    ++store.version;

    const int slot = autoOf[(size_t) idx];
    if (slot >= 0 && autoParams[(size_t) slot] != nullptr)
        autoParams[(size_t) slot]->setValueNotifyingHost (v);
}

void KickForgeAudioProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate = sampleRate;
    for (int s = 0; s < kNumScopes; ++s) rebuildLive (s);
    liveEngine->prepare (sampleRate);
}

bool KickForgeAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

float KickForgeAudioProcessor::getReal (int idx) const
{
    if (auto* pi = info (idx)) return kf::toReal (*pi, getN (idx));
    return 0.0f;
}

void KickForgeAudioProcessor::setReal (int idx, float real)
{
    if (auto* pi = info (idx)) setN (idx, kf::toNorm (*pi, real));
}

float KickForgeAudioProcessor::defaultN (int idx) const
{
    if (auto* pi = info (idx)) return kf::toNorm (*pi, pi->def);
    return 0.0f;
}

//==============================================================================
void KickForgeAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    buffer.clear();
    const int numSamples = buffer.getNumSamples();

    double bpm = hostBpm.load();
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            if (auto b = (*pos).getBpm())
            {
                bpm = *b;
                hostBpm.store (bpm);
            }

    liveEngine->setBpm (bpm);

    if (previewRequested.exchange (false))
        liveEngine->trigger (-1);

    int cursor = 0;

    for (const auto metadata : midi)
    {
        const auto msg = metadata.getMessage();
        const int pos = juce::jlimit (0, numSamples, metadata.samplePosition);

        if (pos > cursor)
        {
            liveEngine->render (buffer, cursor, pos - cursor, nullptr, bpm);
            cursor = pos;
        }

        if (msg.isNoteOn())
            liveEngine->trigger (msg.getNoteNumber());
        else if (msg.isNoteOff())
            liveEngine->noteOff();
        else if (msg.isAllNotesOff() || msg.isAllSoundOff())
            liveEngine->allNotesOff();
        else if (msg.isController())
        {
            const int m = msg.getControllerNumber() - 20;
            if (m >= 0 && m < kf::kMacros && macroParam[(size_t) m] != nullptr)
                macroParam[(size_t) m]->setValueNotifyingHost ((float) msg.getControllerValue() / 127.0f);
        }
    }

    if (cursor < numSamples)
        liveEngine->render (buffer, cursor, numSamples - cursor, nullptr, bpm);

    for (int i = 0; i < kNumSlots; ++i)
    {
        levels[(size_t) i].store (std::max (liveEngine->peak (i), levels[(size_t) i].load() * 0.9f));
        progress[(size_t) i].store (liveEngine->progress (i));
    }

    levels[(size_t) kNumSlots].store (std::max (liveEngine->masterPeakValue(), levels[(size_t) kNumSlots].load() * 0.9f));
    playhead.store (liveEngine->anyActive() ? (float) liveEngine->secondsSinceTrigger() : -1.0f);
    liveEngine->clearPeaks();
}

//==============================================================================
// Samples and folders
bool KickForgeAudioProcessor::loadSample (int slot, const juce::File& file)
{
    if (slot < 0 || slot >= kNumSlots || ! file.existsAsFile())
        return false;

    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));

    if (reader == nullptr || reader->lengthInSamples <= 0)
        return false;

    const int maxLen = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 8.0));
    const int numCh = juce::jmin (2, (int) reader->numChannels);

    auto s = std::make_shared<KickSample>();
    s->audio.setSize (numCh, maxLen);
    reader->read (&s->audio, 0, maxLen, 0, true, numCh > 1);
    s->sampleRate = reader->sampleRate;
    s->path = file.getFullPathName();

    {
        const juce::SpinLock::ScopedLockType lock (sampleLock);
        samples[(size_t) slot].swap (s);
    }

    ++sampleVersion[(size_t) slot];
    ++store.version;
    return true;
}

void KickForgeAudioProcessor::clearSample (int slot)
{
    std::shared_ptr<KickSample> old;

    {
        const juce::SpinLock::ScopedLockType lock (sampleLock);
        old.swap (samples[(size_t) slot]);
    }

    ++sampleVersion[(size_t) slot];
    ++store.version;
}

std::shared_ptr<KickSample> KickForgeAudioProcessor::getSample (int slot) const
{
    const juce::SpinLock::ScopedLockType lock (sampleLock);
    return samples[(size_t) slot];
}

juce::String KickForgeAudioProcessor::getSampleName (int slot) const
{
    const auto s = getSample (slot);
    return s != nullptr ? juce::File (s->path).getFileNameWithoutExtension() : juce::String();
}

void KickForgeAudioProcessor::setMainFolder (const juce::File& folder)
{
    mainFolder = folder;

    juce::Array<juce::File> subs;
    folder.findChildFiles (subs, juce::File::findDirectories, false);
    std::sort (subs.begin(), subs.end(),
               [] (const juce::File& a, const juce::File& b) { return a.getFileName() < b.getFileName(); });

    for (int i = 0; i < kNumSlots; ++i)
    {
        layerFolders[(size_t) i].clear();
        if (! subs.isEmpty()) layerFolders[(size_t) i].push_back (subs[i % subs.size()]);
    }

    ++store.version;
}

void KickForgeAudioProcessor::setLayerFolder (int slot, const juce::File& folder)
{
    layerFolders[(size_t) slot].clear();
    if (folder != juce::File()) layerFolders[(size_t) slot].push_back (folder);
    ++store.version;
}

void KickForgeAudioProcessor::addLayerFolder (int slot, const juce::File& folder)
{
    auto& list = layerFolders[(size_t) slot];
    if (! folder.isDirectory() || list.size() >= 12) return;

    for (const auto& f : list)
        if (f == folder) return;

    list.push_back (folder);
    ++store.version;
}

void KickForgeAudioProcessor::removeLayerFolder (int slot, int index)
{
    auto& list = layerFolders[(size_t) slot];
    if (index < 0 || index >= (int) list.size()) return;
    list.erase (list.begin() + index);
    ++store.version;
}

static juce::Array<juce::File> findSamples (const juce::File& dir)
{
    juce::Array<juce::File> files;
    dir.findChildFiles (files, juce::File::findFiles, true, "*.wav;*.aif;*.aiff;*.flac");
    return files;
}

bool KickForgeAudioProcessor::loadRandomFrom (int slot, const juce::File& folder)
{
    const auto files = findSamples (folder);
    return ! files.isEmpty() && loadSample (slot, files[random.nextInt (files.size())]);
}

void KickForgeAudioProcessor::randomiseLayer (int slot, bool useLayerFolder)
{
    if (randOpts.samples)
    {
        juce::File dir = mainFolder;
        const auto& list = layerFolders[(size_t) slot];
        if (useLayerFolder && ! list.empty()) dir = list[(size_t) random.nextInt ((int) list.size())];
        if (dir.isDirectory()) loadRandomFrom (slot, dir);
    }

    if (randOpts.startEnd)
    {
        setReal (kf::layerIdx (slot, kf::LP_START), random.nextFloat() * random.nextFloat() * 40.0f);
        setReal (kf::layerIdx (slot, kf::LP_END), random.nextFloat() * random.nextFloat() * 120.0f);
    }

    if (randOpts.pitch)
        setReal (kf::layerIdx (slot, kf::LP_PITCH), (random.nextFloat() * 2.0f - 1.0f) * randOpts.pitchRange);
}

void KickForgeAudioProcessor::randomiseRack (int scope)
{
    for (const auto& sv : getRack (scope))
    {
        const auto& ti = kf::fxInfo (sv.type);
        for (int k = 0; k < ti.n; ++k)
        {
            if (ti.p[k].fmt == kf::F_CHOICE || ti.p[k].fmt == kf::F_BOOL) continue;
            const int idx = kf::slotIdx (scope, sv.id, k);
            setN (idx, getN (idx) + (random.nextFloat() - 0.5f) * 2.0f * randOpts.amount);
        }
    }
}

void KickForgeAudioProcessor::randomiseAll (bool useLayerFolders)
{
    auto locked = [this] (int l) { return getReal (kf::layerIdx (l, kf::LP_LOCK)) > 0.5f; };

    for (int l = 0; l < kNumSlots; ++l)
        if (! locked (l))
            randomiseLayer (l, useLayerFolders);

    if (randOpts.fx)
    {
        const bool lockMaster = getReal (kf::globIdx (kf::GP_LOCKFX)) > 0.5f;

        for (int s = 0; s < kNumScopes; ++s)
        {
            if (s < kNumSlots && locked (s)) continue;
            if (s == kNumScopes - 1 && lockMaster) continue;
            randomiseRack (s);
        }
    }

    if (randOpts.shapes)
        for (int m = 0; m < kf::kMods; ++m)
        {
            if (routesForSource (m).empty()) continue;

            std::vector<kf::ShapePt> pts;
            const int n = 4 + random.nextInt (5);

            for (int i = 0; i < n; ++i)
            {
                float x = (float) i / (float) (n - 1);
                if (i > 0 && i < n - 1) x += (random.nextFloat() - 0.5f) * 0.6f / (float) (n - 1);
                pts.push_back ({ x, random.nextFloat(), (random.nextFloat() - 0.5f) * 1.2f });
            }

            pts.front().y = 1.0f;
            pts.back().y = random.nextFloat() * 0.5f;
            setShapePts (m, pts);
        }

    if (randOpts.routes)
        for (int r = 0; r < kf::kMaxRoutes; ++r)
            if (store.routes[r].src.load() >= 0 && store.routes[r].target.load() >= 0)
            {
                const int idx = kf::routeAmtIdx (r);
                setReal (idx, juce::jlimit (-1.0f, 1.0f, getReal (idx) + (random.nextFloat() - 0.5f) * randOpts.amount * 2.0f));
            }

    ++store.version;
}

// Randomise requests that came from modulation (a macro or envelope driving a Randomise switch)
void KickForgeAudioProcessor::handleRandomiseRequests()
{
    const int f = randFlags.exchange (0);
    if (f == 0) return;

    if ((f & 1) != 0) randomiseAll (true);
    else if ((f & 2) != 0) randomiseAll (false);
    else
        for (int l = 0; l < kNumSlots; ++l)
            if ((f & (1 << (2 + l))) != 0 && getReal (kf::layerIdx (l, kf::LP_LOCK)) < 0.5f)
            {
                randomiseLayer (l, true);
                if (randOpts.fx) randomiseRack (l);
            }

    ++store.version;
}

//==============================================================================
// Effect racks
std::vector<KickForgeAudioProcessor::SlotView> KickForgeAudioProcessor::getRack (int scope) const
{
    const juce::ScopedLock sl (cfgLock);
    std::vector<SlotView> out;
    for (const auto& c : cfg[(size_t) scope]) out.push_back ({ c.id, c.type });
    return out;
}

int KickForgeAudioProcessor::findFreeSlot (int scope) const
{
    for (int id = 0; id < kf::kMaxSlots; ++id)
        if (store.slotType[scope][id].load() < 0) return id;
    return -1;
}

static void clearRoutesInRange (kf::Store& st, int lo, int hi)
{
    for (int i = 0; i < kf::kMaxRoutes; ++i)
    {
        auto& r = st.routes[i];
        const int t = r.target.load();

        if (t >= lo && t <= hi)
        {
            r.target.store (-1);
            r.src.store (-1);
            r.amount.store (0.0f);
            st.v[(size_t) kf::routeAmtIdx (i)].store (kf::toNorm (kf::kRouteInfo, 0.0f));
        }
    }
}

int KickForgeAudioProcessor::addFx (int scope, int type, int pos)
{
    const juce::ScopedLock sl (cfgLock);
    const int id = findFreeSlot (scope);
    if (id < 0) return -1;

    kf::applySlotDefaults (store, scope, id, juce::jlimit (0, kf::FX_COUNT - 1, type));
    auto& c = cfg[(size_t) scope];
    if (pos < 0 || pos > (int) c.size()) pos = (int) c.size();
    c.insert (c.begin() + pos, SlotCfg { id, type });

    ++store.version;
    rebuildLive (scope);
    return id;
}

void KickForgeAudioProcessor::removeFx (int scope, int slotId)
{
    const juce::ScopedLock sl (cfgLock);
    auto& c = cfg[(size_t) scope];
    c.erase (std::remove_if (c.begin(), c.end(), [slotId] (const SlotCfg& s) { return s.id == slotId; }), c.end());

    clearRoutesInRange (store, kf::slotIdx (scope, slotId, 0), kf::slotIdx (scope, slotId, kf::kSlotStride - 1));
    irs[(size_t) scope][(size_t) slotId].reset(); irRaw[(size_t) scope][(size_t) slotId].reset(); irApplied[(size_t) scope][(size_t) slotId] = IrApplied();
    store.slotType[scope][slotId].store (-1);
    for (int k = 0; k < kf::kSlotStride; ++k) store.v[(size_t) kf::slotIdx (scope, slotId, k)].store (0.0f);

    ++store.version;
    rebuildLive (scope);
}

void KickForgeAudioProcessor::moveFx (int scope, int fromPos, int toPos)
{
    const juce::ScopedLock sl (cfgLock);
    auto& c = cfg[(size_t) scope];
    if (fromPos < 0 || fromPos >= (int) c.size() || toPos < 0 || toPos >= (int) c.size() || fromPos == toPos) return;

    const SlotCfg item = c[(size_t) fromPos];
    c.erase (c.begin() + fromPos);
    c.insert (c.begin() + toPos, item);

    ++store.version;
    rebuildLive (scope);
}

void KickForgeAudioProcessor::changeFxType (int scope, int slotId, int type)
{
    const juce::ScopedLock sl (cfgLock);
    for (auto& s : cfg[(size_t) scope])
        if (s.id == slotId)
        {
            s.type = type;
            irs[(size_t) scope][(size_t) slotId].reset(); irRaw[(size_t) scope][(size_t) slotId].reset(); irApplied[(size_t) scope][(size_t) slotId] = IrApplied();
            clearRoutesInRange (store, kf::slotIdx (scope, slotId, 0), kf::slotIdx (scope, slotId, kf::kSlotStride - 1));
            kf::applySlotDefaults (store, scope, slotId, type);
        }

    ++store.version;
    rebuildLive (scope);
}

int KickForgeAudioProcessor::duplicateFx (int scope, int slotId)
{
    const juce::ScopedLock sl (cfgLock);
    const auto& c = cfg[(size_t) scope];
    for (size_t i = 0; i < c.size(); ++i)
        if (c[i].id == slotId)
        {
            const int type = c[i].type;
            const int nid = addFx (scope, type, (int) i + 1);
            if (nid >= 0)
            {
                for (int k = 0; k < kf::kSlotStride; ++k)
                    store.v[(size_t) kf::slotIdx (scope, nid, k)].store (store.v[(size_t) kf::slotIdx (scope, slotId, k)].load());

                if (irRaw[(size_t) scope][(size_t) slotId] != nullptr)
                {
                    irRaw[(size_t) scope][(size_t) nid] = irRaw[(size_t) scope][(size_t) slotId];
                    irs[(size_t) scope][(size_t) nid] = irs[(size_t) scope][(size_t) slotId];
                    irApplied[(size_t) scope][(size_t) nid] = irApplied[(size_t) scope][(size_t) slotId];
                    rebuildLive (scope);
                }
            }

            return nid;
        }

    return -1;
}

void KickForgeAudioProcessor::clearRack (int scope)
{
    const juce::ScopedLock sl (cfgLock);
    for (const auto& s : std::vector<SlotCfg> (cfg[(size_t) scope]))
    {
        clearRoutesInRange (store, kf::slotIdx (scope, s.id, 0), kf::slotIdx (scope, s.id, kf::kSlotStride - 1));
        irs[(size_t) scope][(size_t) s.id].reset(); irRaw[(size_t) scope][(size_t) s.id].reset(); irApplied[(size_t) scope][(size_t) s.id] = IrApplied();
        store.slotType[scope][s.id].store (-1);
        for (int k = 0; k < kf::kSlotStride; ++k) store.v[(size_t) kf::slotIdx (scope, s.id, k)].store (0.0f);
    }

    cfg[(size_t) scope].clear();
    ++store.version;
    rebuildLive (scope);
}

std::shared_ptr<RackRt> KickForgeAudioProcessor::buildRack (int scope, double sr) const
{
    const juce::ScopedLock sl (cfgLock);
    auto rack = std::make_shared<RackRt>();

    for (const auto& c : cfg[(size_t) scope])
    {
        RackRt::Item it;
        it.slotId = c.id;
        it.type = c.type;
        it.fx = kf::makeFx (c.type);
        if (c.type == kf::FX_CONV)
            if (auto* cv = dynamic_cast<kf::FxConv*> (it.fx.get())) cv->setIR (irs[(size_t) scope][(size_t) c.id]);
        it.fx->prepare (sr);
        for (float& x : it.cacheN) x = -1.0f;
        for (float& x : it.real) x = 0.0f;
        rack->items.push_back (std::move (it));
    }

    return rack;
}

void KickForgeAudioProcessor::rebuildLive (int scope)
{
    collectGarbage();
    auto fresh = buildRack (scope, currentSampleRate);

    {
        const juce::SpinLock::ScopedLockType lock (liveLock);
        graveyard.push_back (std::move (liveRack[(size_t) scope]));
        liveRack[(size_t) scope] = std::move (fresh);
        ++rackVer[(size_t) scope];
    }

    graveyardTime = juce::Time::getMillisecondCounterHiRes();
}

bool KickForgeAudioProcessor::fetchLiveRack (int scope, std::shared_ptr<RackRt>& dst, int& ver) const
{
    const juce::SpinLock::ScopedTryLockType lock (liveLock);
    if (! lock.isLocked()) return false;

    dst = liveRack[(size_t) scope];
    ver = rackVer[(size_t) scope].load();
    return true;
}

bool KickForgeAudioProcessor::loadIR (int scope, int slotId, const juce::File& file)
{
    if (scope < 0 || scope >= kNumScopes || slotId < 0 || slotId >= kf::kMaxSlots) return false;

    std::unique_ptr<juce::AudioFormatReader> reader (formatManager.createReaderFor (file));
    if (reader == nullptr || reader->lengthInSamples <= 0) return false;

    const int len = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 3.0));
    juce::AudioBuffer<float> buf (2, len);
    buf.clear();
    reader->read (&buf, 0, len, 0, true, reader->numChannels > 1);
    if (reader->numChannels == 1) buf.copyFrom (1, 0, buf, 0, 0, len);

    auto ir = std::make_shared<kf::IRData>();
    ir->sr = reader->sampleRate;
    ir->l.assign (buf.getReadPointer (0), buf.getReadPointer (0) + len);
    ir->r.assign (buf.getReadPointer (1), buf.getReadPointer (1) + len);
    ir->name = file.getFullPathName().toStdString();

    {
        const juce::ScopedLock sl (cfgLock);
        irRaw[(size_t) scope][(size_t) slotId] = ir;
        irApplied[(size_t) scope][(size_t) slotId] = IrApplied();
    }

    applyIrEdit (scope, slotId);   // the edit knobs keep their settings when an impulse response is replaced
    ++store.version;
    return true;
}

void KickForgeAudioProcessor::applyIrEdit (int scope, int slotId)
{
    std::shared_ptr<const kf::IRData> raw;

    {
        const juce::ScopedLock sl (cfgLock);
        raw = irRaw[(size_t) scope][(size_t) slotId];
    }

    if (raw == nullptr) return;

    float vals[5];
    for (int k = 0; k < 5; ++k) vals[k] = getReal (kf::slotIdx (scope, slotId, 5 + k));

    kf::IrEdit e;
    e.startMs = vals[0]; e.endMs = vals[1]; e.stretch = vals[2]; e.fadeMs = vals[3]; e.reverse = vals[4] > 0.5f;
    std::shared_ptr<const kf::IRData> edited = kf::processIR (*raw, raw->sr, e);

    {
        const juce::ScopedLock sl (cfgLock);
        irs[(size_t) scope][(size_t) slotId] = edited;
        for (int k = 0; k < 5; ++k) irApplied[(size_t) scope][(size_t) slotId].v[k] = vals[k];
    }

    rebuildLive (scope);
}

void KickForgeAudioProcessor::updateIrEdits()
{
    for (int scope = 0; scope < kNumScopes; ++scope)
        for (const auto& sv : getRack (scope))
        {
            if (sv.type != kf::FX_CONV) continue;

            bool changed = false;
            {
                const juce::ScopedLock sl (cfgLock);
                if (irRaw[(size_t) scope][(size_t) sv.id] == nullptr) continue;

                for (int k = 0; k < 5; ++k)
                    changed = changed || std::fabs (getReal (kf::slotIdx (scope, sv.id, 5 + k)) - irApplied[(size_t) scope][(size_t) sv.id].v[k]) > 1.0e-4f;
            }

            if (changed) applyIrEdit (scope, sv.id);
        }
}

juce::String KickForgeAudioProcessor::getIRName (int scope, int slotId) const
{
    const juce::ScopedLock sl (cfgLock);
    const auto& ir = irRaw[(size_t) scope][(size_t) slotId];
    return ir != nullptr ? juce::File (juce::String (ir->name)).getFileName() : juce::String();
}

std::shared_ptr<const kf::IRData> KickForgeAudioProcessor::getIR (int scope, int slotId) const
{
    const juce::ScopedLock sl (cfgLock);
    return irs[(size_t) scope][(size_t) slotId];
}

void KickForgeAudioProcessor::collectGarbage()
{
    if (! graveyard.empty() && juce::Time::getMillisecondCounterHiRes() - graveyardTime > 1500.0)
        graveyard.clear();
}

//==============================================================================
// Modulation routing
int KickForgeAudioProcessor::addRoute (int src, int target, int mode, float amount)
{
    for (int r = 0; r < kf::kMaxRoutes; ++r)
        if (store.routes[r].src.load() == src && store.routes[r].target.load() == target) return r;

    for (int r = 0; r < kf::kMaxRoutes; ++r)
        if (store.routes[r].src.load() < 0)
        {
            auto& rt = store.routes[r];
            rt.target.store (-1);
            rt.src.store (src);
            rt.mode.store (mode);
            rt.amount.store (amount);
            store.v[(size_t) kf::routeAmtIdx (r)].store (kf::toNorm (kf::kRouteInfo, amount));
            rt.target.store (target);
            ++store.version;
            return r;
        }

    return -1;
}

bool KickForgeAudioProcessor::retargetRoute (int r, int newSrc, int newTarget)
{
    if (r < 0 || r >= kf::kMaxRoutes || store.routes[r].src.load() < 0) return false;
    if (newSrc < 0 || newSrc >= kf::kSources || info (newTarget) == nullptr) return false;
    if (newTarget == kf::routeAmtIdx (r)) return false;   // a route cannot modulate its own amount

    auto& rt = store.routes[r];
    rt.target.store (-1);
    rt.src.store (newSrc);
    rt.target.store (newTarget);
    ++store.version;
    return true;
}

void KickForgeAudioProcessor::removeRoute (int r)
{
    if (r < 0 || r >= kf::kMaxRoutes) return;
    clearRoutesInRange (store, kf::routeAmtIdx (r), kf::routeAmtIdx (r));
    store.routes[r].target.store (-1);
    store.routes[r].src.store (-1);
    store.routes[r].amount.store (0.0f);
    store.v[(size_t) kf::routeAmtIdx (r)].store (kf::toNorm (kf::kRouteInfo, 0.0f));
    ++store.version;
}

std::vector<int> KickForgeAudioProcessor::routesForTarget (int target) const
{
    std::vector<int> out;
    for (int r = 0; r < kf::kMaxRoutes; ++r)
        if (store.routes[r].src.load() >= 0 && store.routes[r].target.load() == target) out.push_back (r);
    return out;
}

std::vector<int> KickForgeAudioProcessor::routesForSource (int src) const
{
    std::vector<int> out;
    for (int r = 0; r < kf::kMaxRoutes; ++r)
        if (store.routes[r].src.load() == src && store.routes[r].target.load() >= 0) out.push_back (r);
    return out;
}

int KickForgeAudioProcessor::firstFreeModulator() const
{
    for (int m = 0; m < kf::kMods; ++m)
        if (routesForSource (m).empty()) return m;
    return -1;
}

std::vector<kf::ShapePt> KickForgeAudioProcessor::getShapePts (int m) const
{
    const juce::ScopedLock sl (shapeLock);
    return shapePts[(size_t) juce::jlimit (0, kf::kMods - 1, m)];
}

void KickForgeAudioProcessor::setShapePts (int m, std::vector<kf::ShapePt> pts)
{
    if (m < 0 || m >= kf::kMods) return;

    for (auto& q : pts) { q.x = kf::clamp01 (q.x); q.y = kf::clamp01 (q.y); q.c = juce::jlimit (-1.0f, 1.0f, q.c); }
    std::stable_sort (pts.begin(), pts.end(), [] (const kf::ShapePt& a, const kf::ShapePt& b) { return a.x < b.x; });

    if (pts.empty())
    {
        kf::ShapePt p;
        p.x = 0.0f; p.y = 1.0f;
        pts.push_back (p);
    }

    if (pts.front().x > 0.0f)
    {
        kf::ShapePt p;
        p.x = 0.0f; p.y = pts.front().y;
        pts.insert (pts.begin(), p);
    }

    if (pts.back().x < 1.0f)
    {
        kf::ShapePt p;
        p.x = 1.0f; p.y = pts.back().y;
        pts.push_back (p);
    }

    float table[kf::kShapeN];
    kf::renderShape (pts, table);
    for (int i = 0; i < kf::kShapeN; ++i) store.shapes[(size_t) m][(size_t) i].store (table[i], std::memory_order_relaxed);

    {
        const juce::ScopedLock sl (shapeLock);
        shapePts[(size_t) m] = std::move (pts);
    }

    ++store.version;
}

void KickForgeAudioProcessor::shapePreset (int m, int preset)
{
    setShapePts (m, kf::presetPoints (preset, (unsigned) juce::Random::getSystemRandom().nextInt()));
}

void KickForgeAudioProcessor::smoothShape (int m)
{
    float t[kf::kShapeN], u[kf::kShapeN];
    kf::renderShape (getShapePts (m), t);

    for (int pass = 0; pass < 2; ++pass)
    {
        for (int i = 0; i < kf::kShapeN; ++i)
        {
            float sum = 0.0f;
            int count = 0;
            for (int k = std::max (0, i - 3); k <= std::min (kf::kShapeN - 1, i + 3); ++k) { sum += t[k]; ++count; }
            u[i] = sum / (float) count;
        }

        std::copy (u, u + kf::kShapeN, t);
    }

    setShapePts (m, kf::tableToPoints (t));
}

// Shapes travel through the system clipboard, so they can also be pasted into another KickForge
void KickForgeAudioProcessor::copyShape (int m)
{
    juce::SystemClipboard::copyTextToClipboard ("KFSHAPE:" + juce::String (kf::shapeToString (getShapePts (m))));
}

bool KickForgeAudioProcessor::hasShapeClip() const
{
    return juce::SystemClipboard::getTextFromClipboard().startsWith ("KFSHAPE:");
}

bool KickForgeAudioProcessor::pasteShape (int m)
{
    const auto text = juce::SystemClipboard::getTextFromClipboard();
    if (! text.startsWith ("KFSHAPE:")) return false;

    auto pts = kf::shapeFromString (text.fromFirstOccurrenceOf ("KFSHAPE:", false, false).toStdString());
    if (pts.size() < 2) return false;

    setShapePts (m, pts);
    return true;
}

//==============================================================================
// Host automation slots
int KickForgeAudioProcessor::findAutoSlot (int paramIdx) const
{
    return (paramIdx >= 0 && (size_t) paramIdx < autoOf.size()) ? (int) autoOf[(size_t) paramIdx] : -1;
}

juce::String KickForgeAudioProcessor::getAutoSlotName (int slot) const
{
    juce::String n = "Auto " + juce::String (slot + 1);
    const int idx = (slot >= 0 && slot < kAutoSlots) ? autoTarget[(size_t) slot].load() : -1;
    if (idx >= 0) n << ": " << juce::String (kf::targetName (store, idx));
    return n;
}

void KickForgeAudioProcessor::clearAutoSlot (int slot)
{
    if (slot < 0 || slot >= kAutoSlots) return;

    const int idx = autoTarget[(size_t) slot].exchange (-1);
    if (idx >= 0 && (size_t) idx < autoOf.size() && autoOf[(size_t) idx] == slot) autoOf[(size_t) idx] = -1;
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withParameterInfoChanged (true));
}

void KickForgeAudioProcessor::assignAutoSlot (int slot, int paramIdx)
{
    if (slot < 0 || slot >= kAutoSlots || info (paramIdx) == nullptr) return;

    const int old = findAutoSlot (paramIdx);
    if (old >= 0 && old != slot) clearAutoSlot (old);
    clearAutoSlot (slot);

    autoTarget[(size_t) slot].store (paramIdx);
    autoOf[(size_t) paramIdx] = (short) slot;

    if (autoParams[(size_t) slot] != nullptr) autoParams[(size_t) slot]->setValueNotifyingHost (getN (paramIdx));
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withParameterInfoChanged (true));
}

void KickForgeAudioProcessor::autoSlotMoved (int slot, float value)
{
    const int idx = autoTarget[(size_t) slot].load();
    if (idx < 0 || idx >= kf::kNumParams) return;

    store.v[(size_t) idx].store (kf::clamp01 (value), std::memory_order_relaxed);
    ++autoVersion;
}

void KickForgeAudioProcessor::beginGesture (int paramIdx)
{
    const int slot = findAutoSlot (paramIdx);
    if (slot >= 0 && autoParams[(size_t) slot] != nullptr) autoParams[(size_t) slot]->beginChangeGesture();
}

void KickForgeAudioProcessor::endGesture (int paramIdx)
{
    const int slot = findAutoSlot (paramIdx);
    if (slot >= 0 && autoParams[(size_t) slot] != nullptr) autoParams[(size_t) slot]->endChangeGesture();
}

//==============================================================================
// Undo / redo: the whole patch is saved as text once an edit has settled
void KickForgeAudioProcessor::undoTick (bool userBusy)
{
    const int v = store.version.load();
    const double now = juce::Time::getMillisecondCounterHiRes();

    if (undoSeenVersion < 0)
    {
        if (auto xml = toTree().createXml()) undoCurrent = xml->toString();
        undoSeenVersion = v;
        return;
    }

    if (v != undoSeenVersion)
    {
        undoSeenVersion = v;
        undoDirty = true;
        undoChangeMs = now;
    }

    if (undoDirty && ! userBusy && now - undoChangeMs > 400.0)
        undoCapture();
}

void KickForgeAudioProcessor::undoCapture()
{
    undoDirty = false;
    auto xml = toTree().createXml();
    if (xml == nullptr) return;

    const auto snap = xml->toString();
    if (snap == undoCurrent) return;

    undoStack.push_back (undoCurrent);
    if (undoStack.size() > 100) undoStack.erase (undoStack.begin());
    undoCurrent = snap;
    redoStack.clear();
}

void KickForgeAudioProcessor::applySnapshot (const juce::String& xml)
{
    if (auto parsed = juce::parseXML (xml))
    {
        const auto tree = juce::ValueTree::fromXml (*parsed);
        if (tree.isValid() && tree.hasType ("KF3")) fromTree (tree, false, true);
    }

    undoSeenVersion = store.version.load();
    undoDirty = false;
}

bool KickForgeAudioProcessor::undo()
{
    if (undoDirty) undoCapture();
    if (undoStack.empty()) return false;

    redoStack.push_back (undoCurrent);
    undoCurrent = undoStack.back();
    undoStack.pop_back();
    applySnapshot (undoCurrent);
    return true;
}

bool KickForgeAudioProcessor::redo()
{
    if (undoDirty) undoCapture();
    if (redoStack.empty()) return false;

    undoStack.push_back (undoCurrent);
    undoCurrent = redoStack.back();
    redoStack.pop_back();
    applySnapshot (undoCurrent);
    return true;
}

//==============================================================================
// Settings that stay with the user (theme, preset folder)
void KickForgeAudioProcessor::loadSettings()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "KickForge";
    o.filenameSuffix = ".settings";
    o.folderName = "KickForge";
    o.osxLibrarySubFolder = "Application Support";
    o.commonToAllUsers = false;
    o.ignoreCaseOfKeyNames = true;

    settings = std::make_unique<juce::PropertiesFile> (o);

    themeName = settings->getValue ("themeName", "");
    if (themeName.isEmpty())   // version 3.2 stored a number
    {
        static const char* old[4] = { "Legacy", "Midnight", "Graphite", "Daylight" };
        themeName = old[juce::jlimit (0, 3, settings->getIntValue ("theme", 0))];
    }

    // the example themes and the format description go into the Themes folder once per version
    if (settings->getValue ("themesVersion", "") != "3.3")
    {
        ui::ThemeLibrary::exportExamples (getThemeFolder());
        settings->setValue ("themesVersion", "3.3");
        settings->saveIfNeeded();
    }
}

void KickForgeAudioProcessor::setThemeName (const juce::String& n)
{
    themeName = n;

    if (settings != nullptr)
    {
        settings->setValue ("themeName", n);
        settings->saveIfNeeded();
    }
}

void KickForgeAudioProcessor::setPresetBase (const juce::File& dir)
{
    if (settings != nullptr)
    {
        settings->setValue ("presetBase", dir.getFullPathName());
        settings->saveIfNeeded();
    }
}

juce::File KickForgeAudioProcessor::getPresetBase() const
{
    if (settings != nullptr)
    {
        const auto custom = settings->getValue ("presetBase");
        if (custom.isNotEmpty() && juce::File (custom).isDirectory()) return juce::File (custom);
    }

    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("KickForge");
}

//==============================================================================
// Init, presets and state
void KickForgeAudioProcessor::initLayer (int l)
{
    clearSample (l);
    clearRack (l);
    clearRoutesInRange (store, kf::layerIdx (l, 0), kf::layerIdx (l, kf::kLayerStride - 1));
    clearRoutesInRange (store, kf::layerIdx (l, kf::kLayerStride), kf::layerIdx (l, kf::LP_TOTAL - 1));

    for (int p = 0; p < kf::LP_TOTAL; ++p)
        store.v[(size_t) kf::layerIdx (l, p)].store (kf::toNorm (kf::kLayerInfo[p], kf::kLayerInfo[p].def));

    layerFolders[(size_t) l].clear();
    ++store.version;
}

// keepPerformanceControls: undo / redo leave the output level and the 16 macros where the player put them
void KickForgeAudioProcessor::initPatch (bool keepPerformanceControls)
{
    for (int l = 0; l < kNumSlots; ++l) initLayer (l);
    clearRack (kNumScopes - 1);

    for (int r = 0; r < kf::kMaxRoutes; ++r)
    {
        store.routes[r].target.store (-1);
        store.routes[r].src.store (-1);
        store.routes[r].amount.store (0.0f);
        store.v[(size_t) kf::routeAmtIdx (r)].store (kf::toNorm (kf::kRouteInfo, 0.0f));
    }

    for (int m = 0; m < kf::kMods; ++m)
    {
        for (int p = 0; p < kf::MP_COUNT; ++p)
            store.v[(size_t) kf::modIdx (m, p)].store (kf::toNorm (kf::kModInfo[p], kf::kModInfo[p].def));
        setShapePts (m, kf::presetPoints (4));
    }

    for (int g = 0; g < kf::GP_COUNT; ++g)
        store.v[(size_t) kf::globIdx (g)].store (kf::toNorm (kf::kGlobalInfo[g], kf::kGlobalInfo[g].def));

    if (! keepPerformanceControls)
    {
        if (auto* p = apvts.getParameter ("out")) p->setValueNotifyingHost (p->getDefaultValue());
        for (auto* p : macroParam) if (p != nullptr) p->setValueNotifyingHost (p->getDefaultValue());
    }

    patchName = "Init";
    ++store.version;
}

juce::File KickForgeAudioProcessor::presetRoot (bool fxChains) const
{
    auto dir = getPresetBase().getChildFile (fxChains ? "FX Chains" : "Patches");
    dir.createDirectory();
    return dir;
}

std::vector<juce::File> KickForgeAudioProcessor::listPresets (bool fxChains) const
{
    juce::Array<juce::File> files;
    presetRoot (fxChains).findChildFiles (files, juce::File::findFiles, true, fxChains ? "*.kffx" : "*.kfpatch");
    std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFullPathName() < b.getFullPathName(); });
    return std::vector<juce::File> (files.begin(), files.end());
}

juce::ValueTree KickForgeAudioProcessor::toTree (bool forHost)
{
    juce::ValueTree t ("KF3");
    t.setProperty ("name", patchName, nullptr);
    t.setProperty ("folder", mainFolder.getFullPathName(), nullptr);

    juce::String ps;
    for (int i = 0; i < kf::kNumParams; ++i)
        if (auto* pi = info (i))
            if (std::fabs (getN (i) - kf::toNorm (*pi, pi->def)) > 1.0e-5f)
                ps << i << ":" << juce::String (getN (i), 5) << ",";
    t.setProperty ("params", ps, nullptr);

    juce::String rs;
    {
        const juce::ScopedLock sl (cfgLock);
        for (int s = 0; s < kNumScopes; ++s)
            for (const auto& c : cfg[(size_t) s]) rs << s << "." << c.id << "." << c.type << ",";
    }
    t.setProperty ("racks", rs, nullptr);

    juce::String irString;
    {
        const juce::ScopedLock sl (cfgLock);
        for (int s = 0; s < kNumScopes; ++s)
            for (int id = 0; id < kf::kMaxSlots; ++id)
                if (irRaw[(size_t) s][(size_t) id] != nullptr) irString << s << "." << id << "=" << juce::String (irRaw[(size_t) s][(size_t) id]->name) << ";";
    }
    t.setProperty ("irs", irString, nullptr);

    // routes keep their index: other routes can modulate their amounts
    juce::String routes;
    for (int r = 0; r < kf::kMaxRoutes; ++r)
    {
        const auto& rt = store.routes[r];
        if (rt.src.load() >= 0 && rt.target.load() >= 0)
            routes << r << "," << rt.src.load() << "," << rt.target.load() << "," << rt.mode.load() << ","
                   << juce::String (kf::toReal (kf::kRouteInfo, getN (kf::routeAmtIdx (r))), 4) << ";";
    }
    t.setProperty ("routes", routes, nullptr);

    for (int m = 0; m < kf::kMods; ++m)
        t.setProperty ("pts" + juce::String (m), juce::String (kf::shapeToString (getShapePts (m))), nullptr);

    for (int l = 0; l < kNumSlots; ++l)
    {
        const auto s = getSample (l);
        t.setProperty ("path" + juce::String (l), s != nullptr ? s->path : juce::String(), nullptr);

        juce::StringArray folders;
        for (const auto& f : layerFolders[(size_t) l]) folders.add (f.getFullPathName());
        t.setProperty ("lfolders" + juce::String (l), folders.joinIntoString ("|"), nullptr);
    }

    if (forHost)
    {
        juce::String am;
        for (int i = 0; i < kAutoSlots; ++i)
            if (autoTarget[(size_t) i].load() >= 0) am << i << "=" << autoTarget[(size_t) i].load() << ";";
        t.setProperty ("automap", am, nullptr);
    }

    t.addChild (apvts.copyState(), -1, nullptr);
    return t;
}

void KickForgeAudioProcessor::fromTree (const juce::ValueTree& t, bool fromHost, bool keepPerformanceControls)
{
    // keep what is already loaded, so undo does not read the same files from disk again
    std::array<std::shared_ptr<KickSample>, kNumSlots> keepSamples;
    {
        const juce::SpinLock::ScopedLockType lock (sampleLock);
        keepSamples = samples;
    }
    const auto keepIr = irRaw;

    initPatch (keepPerformanceControls);

    patchName = t.getProperty ("name", "Init").toString();
    mainFolder = juce::File (t.getProperty ("folder").toString());

    {
        const juce::ScopedLock sl (cfgLock);
        juce::StringArray toks;
        toks.addTokens (t.getProperty ("racks").toString(), ",", "");

        for (const auto& tk : toks)
        {
            juce::StringArray f;
            f.addTokens (tk, ".", "");
            if (f.size() != 3) continue;

            const int s = f[0].getIntValue(), id = f[1].getIntValue(), type = f[2].getIntValue();
            if (s < 0 || s >= kNumScopes || id < 0 || id >= kf::kMaxSlots || type < 0 || type >= kf::FX_COUNT) continue;
            if (store.slotType[s][id].load() >= 0) continue;

            kf::applySlotDefaults (store, s, id, type);
            cfg[(size_t) s].push_back ({ id, type });
        }
    }

    for (int s = 0; s < kNumScopes; ++s) rebuildLive (s);

    {
        juce::StringArray toks;
        toks.addTokens (t.getProperty ("params").toString(), ",", "");

        for (const auto& tk : toks)
        {
            const int c = tk.indexOfChar (':');
            if (c < 1) continue;
            const int idx = tk.substring (0, c).getIntValue();
            if (info (idx) != nullptr) store.v[(size_t) idx].store (kf::clamp01 (tk.substring (c + 1).getFloatValue()));
        }
    }

    {
        juce::StringArray toks;
        toks.addTokens (t.getProperty ("irs").toString(), ";", "");

        for (const auto& tk : toks)
        {
            const int eq = tk.indexOfChar ('=');
            if (eq < 3) continue;

            juce::StringArray f;
            f.addTokens (tk.substring (0, eq), ".", "");
            if (f.size() != 2) continue;

            const int s = f[0].getIntValue(), id = f[1].getIntValue();
            if (s < 0 || s >= kNumScopes || id < 0 || id >= kf::kMaxSlots) continue;

            const auto path = tk.substring (eq + 1);
            const auto& old = keepIr[(size_t) s][(size_t) id];

            if (old != nullptr && juce::String (old->name) == path)
            {
                {
                    const juce::ScopedLock sl (cfgLock);
                    irRaw[(size_t) s][(size_t) id] = old;
                }

                applyIrEdit (s, id);
            }
            else
            {
                loadIR (s, id, juce::File (path));
            }
        }
    }

    {
        juce::StringArray toks;
        toks.addTokens (t.getProperty ("routes").toString(), ";", "");

        for (const auto& tk : toks)
        {
            juce::StringArray f;
            f.addTokens (tk, ",", "");

            if (f.size() == 5)
            {
                const int r = f[0].getIntValue(), src = f[1].getIntValue(), target = f[2].getIntValue();

                if (r >= 0 && r < kf::kMaxRoutes && src >= 0 && src < kf::kSources && info (target) != nullptr)
                {
                    auto& rt = store.routes[r];
                    const float amount = f[4].getFloatValue();
                    rt.target.store (-1);
                    rt.src.store (src);
                    rt.mode.store (f[3].getIntValue());
                    rt.amount.store (amount);
                    store.v[(size_t) kf::routeAmtIdx (r)].store (kf::toNorm (kf::kRouteInfo, amount));
                    rt.target.store (target);
                }
            }
            else if (f.size() == 4)   // patches from before 3.2
            {
                const int src = f[0].getIntValue(), target = f[1].getIntValue();
                if (src >= 0 && src < kf::kSources && info (target) != nullptr)
                    addRoute (src, target, f[2].getIntValue(), f[3].getFloatValue());
            }
        }
    }

    for (int m = 0; m < kf::kMods; ++m)
    {
        const auto text = t.getProperty ("pts" + juce::String (m)).toString();

        if (text.isNotEmpty())
        {
            auto pts = kf::shapeFromString (text.toStdString());
            if (pts.size() >= 2) setShapePts (m, pts);
        }
        else
        {
            juce::StringArray old;                     // patches from before 3.2 stored 256 table values
            old.addTokens (t.getProperty ("shape" + juce::String (m)).toString(), ",", "");

            if (old.size() == kf::kShapeN)
            {
                float table[kf::kShapeN];
                for (int i = 0; i < kf::kShapeN; ++i) table[i] = kf::clamp01 (old[i].getFloatValue());
                setShapePts (m, kf::tableToPoints (table));
            }
        }
    }

    for (int l = 0; l < kNumSlots; ++l)
    {
        const auto path = t.getProperty ("path" + juce::String (l)).toString();

        if (path.isNotEmpty())
        {
            if (keepSamples[(size_t) l] != nullptr && keepSamples[(size_t) l]->path == path)
            {
                {
                    const juce::SpinLock::ScopedLockType lock (sampleLock);
                    samples[(size_t) l] = keepSamples[(size_t) l];
                }

                ++sampleVersion[(size_t) l];
            }
            else
            {
                loadSample (l, juce::File (path));
            }
        }

        layerFolders[(size_t) l].clear();
        const auto lf = t.getProperty ("lfolders" + juce::String (l)).toString();

        if (lf.isNotEmpty())
        {
            juce::StringArray parts;
            parts.addTokens (lf, "|", "");
            for (const auto& p : parts) if (p.isNotEmpty()) layerFolders[(size_t) l].push_back (juce::File (p));
        }
        else
        {
            const auto one = t.getProperty ("lfolder" + juce::String (l)).toString();   // before 3.2
            if (one.isNotEmpty()) layerFolders[(size_t) l].push_back (juce::File (one));
        }
    }

    const auto a = t.getChildWithName (apvts.state.getType());
    if (a.isValid() && ! keepPerformanceControls) apvts.replaceState (a);

    if (fromHost)
    {
        for (int i = 0; i < kAutoSlots; ++i) autoTarget[(size_t) i].store (-1);
        std::fill (autoOf.begin(), autoOf.end(), (short) -1);

        juce::StringArray toks;
        toks.addTokens (t.getProperty ("automap").toString(), ";", "");

        for (const auto& tk : toks)
        {
            const int eq = tk.indexOfChar ('=');
            if (eq < 1) continue;

            const int slot = tk.substring (0, eq).getIntValue(), idx = tk.substring (eq + 1).getIntValue();
            if (slot < 0 || slot >= kAutoSlots || info (idx) == nullptr) continue;

            autoTarget[(size_t) slot].store (idx);
            autoOf[(size_t) idx] = (short) slot;
            if (autoParams[(size_t) slot] != nullptr) autoParams[(size_t) slot]->syncSilently (getN (idx));
        }

        updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withParameterInfoChanged (true));
    }

    ++store.version;
}

bool KickForgeAudioProcessor::savePatch (const juce::String& name)
{
    if (name.trim().isEmpty()) return false;
    patchName = name.trim();

    auto tree = toTree();
    tree.setProperty ("name", patchName, nullptr);

    if (auto xml = tree.createXml())
        return xml->writeTo (presetRoot (false).getChildFile (juce::File::createLegalFileName (patchName) + ".kfpatch"));

    return false;
}

bool KickForgeAudioProcessor::loadPatch (const juce::File& file)
{
    if (auto xml = juce::parseXML (file))
    {
        const auto tree = juce::ValueTree::fromXml (*xml);
        if (! tree.isValid() || ! tree.hasType ("KF3")) return false;

        fromTree (tree);
        patchName = file.getFileNameWithoutExtension();
        return true;
    }

    return false;
}

bool KickForgeAudioProcessor::saveFxChain (int scope, const juce::String& name)
{
    if (name.trim().isEmpty()) return false;

    juce::ValueTree t ("KFFX");
    for (const auto& sv : getRack (scope))
    {
        juce::ValueTree s ("Slot");
        const auto& ti = kf::fxInfo (sv.type);
        juce::String vals;
        for (int k = 0; k < ti.n; ++k) vals << juce::String (getN (kf::slotIdx (scope, sv.id, k)), 5) << ",";

        s.setProperty ("type", sv.type, nullptr);
        s.setProperty ("on", getN (kf::slotIdx (scope, sv.id, kf::kOnK)), nullptr);
        s.setProperty ("p", vals, nullptr);
        {
            const juce::ScopedLock sl (cfgLock);
            const auto& ir = irs[(size_t) scope][(size_t) sv.id];
            if (ir != nullptr) s.setProperty ("ir", juce::String (ir->name), nullptr);
        }
        t.addChild (s, -1, nullptr);
    }

    if (auto xml = t.createXml())
        return xml->writeTo (presetRoot (true).getChildFile (juce::File::createLegalFileName (name.trim()) + ".kffx"));

    return false;
}

bool KickForgeAudioProcessor::loadFxChain (int scope, const juce::File& file)
{
    auto xml = juce::parseXML (file);
    if (xml == nullptr) return false;

    const auto t = juce::ValueTree::fromXml (*xml);
    if (! t.isValid() || ! t.hasType ("KFFX")) return false;

    clearRack (scope);

    for (int i = 0; i < t.getNumChildren(); ++i)
    {
        const auto s = t.getChild (i);
        const int type = (int) s.getProperty ("type", 0);
        if (type < 0 || type >= kf::FX_COUNT) continue;

        const int id = addFx (scope, type);
        if (id < 0) break;

        juce::StringArray vals;
        vals.addTokens (s.getProperty ("p").toString(), ",", "");
        const int n = kf::fxInfo (type).n;
        for (int k = 0; k < n && k < vals.size(); ++k) store.v[(size_t) kf::slotIdx (scope, id, k)].store (kf::clamp01 (vals[k].getFloatValue()));
        store.v[(size_t) kf::slotIdx (scope, id, kf::kOnK)].store ((float) s.getProperty ("on", 1.0));
        const auto irPath = s.getProperty ("ir").toString();
        if (type == kf::FX_CONV && irPath.isNotEmpty()) loadIR (scope, id, juce::File (irPath));
    }

    ++store.version;
    return true;
}

void KickForgeAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = toTree (true).createXml())
        copyXmlToBinary (*xml, destData);
}

void KickForgeAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        const auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.isValid() && tree.hasType ("KF3")) fromTree (tree, true);
    }
}

//==============================================================================
// Offline rendering (preview + export)
bool KickForgeAudioProcessor::renderOffline (Engine& e, double sr, double maxSeconds, juce::AudioBuffer<float>& sum,
                                             std::array<juce::AudioBuffer<float>, kNumSlots>* layers)
{
    juce::ScopedNoDenormals noDenormals;

    e.prepare (sr);
    if (e.racksStale()) e.syncRacks();
    e.setBpm (hostBpm.load());
    e.trigger (-1);

    const double longest = e.longestSeconds();
    if (longest <= 0.0)
        return false;

    const double secs = std::min (maxSeconds, longest + e.tailSeconds());
    const int n = juce::jmax (64, (int) (secs * sr));

    sum.setSize (2, n);
    sum.clear();

    if (layers != nullptr)
        for (auto& b : *layers) { b.setSize (2, n); b.clear(); }

    e.render (sum, 0, n, layers, hostBpm.load());
    return true;
}

juce::uint64 KickForgeAudioProcessor::computeHash() const
{
    juce::uint64 h = 1469598103934665603ull;
    auto mix = [&h] (juce::uint32 v) { h ^= v; h *= 1099511628211ull; };
    auto mixF = [&mix] (float f) { juce::uint32 bits = 0; std::memcpy (&bits, &f, sizeof (bits)); mix (bits); };

    mix ((juce::uint32) store.version.load());
    mixF (outP->load());
    for (auto* m : macroP) mixF (m->load());
    mix ((juce::uint32) autoVersion.load());
    for (const auto& v : sampleVersion) mix ((juce::uint32) v.load());
    for (const auto& v : rackVer) mix ((juce::uint32) v.load());
    return h;
}

bool KickForgeAudioProcessor::previewNeedsUpdate() const
{
    return computeHash() != lastPreviewHash
        && juce::Time::getMillisecondCounterHiRes() - lastPreviewMs > 70.0;
}

void KickForgeAudioProcessor::renderPreview()
{
    collectGarbage();
    lastPreviewHash = computeHash();
    lastPreviewMs = juce::Time::getMillisecondCounterHiRes();

    const double sr = 44100.0;
    juce::AudioBuffer<float> sum;
    std::array<juce::AudioBuffer<float>, kNumSlots> layers;

    Preview pv;
    pv.sr = sr;

    if (renderOffline (*previewEngine, sr, 1.6, sum, &layers))
    {
        const int n = sum.getNumSamples();
        pv.n = n;
        pv.peak = sum.getMagnitude (0, n);

        auto toMono = [n] (const juce::AudioBuffer<float>& b, std::vector<float>& out)
        {
            out.resize ((size_t) n);
            const float* l = b.getReadPointer (0);
            const float* r = b.getReadPointer (1);
            for (int i = 0; i < n; ++i) out[(size_t) i] = 0.5f * (l[i] + r[i]);
        };

        toMono (sum, pv.sum);

        bool anySolo = false;
        for (int i = 0; i < kNumSlots; ++i) anySolo = anySolo || getReal (kf::layerIdx (i, kf::LP_SOLO)) > 0.5f;

        std::vector<float> mix ((size_t) n, 0.0f);

        for (int i = 0; i < kNumSlots; ++i)
        {
            const bool osc = getReal (kf::layerIdx (i, kf::LP_SRC)) > 0.5f;
            pv.present[(size_t) i] = osc || getSample (i) != nullptr;
            pv.audible[(size_t) i] = pv.present[(size_t) i] && getReal (kf::layerIdx (i, kf::LP_MUTE)) < 0.5f
                                     && (! anySolo || getReal (kf::layerIdx (i, kf::LP_SOLO)) > 0.5f);
            toMono (layers[(size_t) i], pv.layer[(size_t) i]);

            if (pv.audible[(size_t) i])
                for (int k = 0; k < n; ++k) mix[(size_t) k] += pv.layer[(size_t) i][(size_t) k];
        }

        const int cn = std::min (n, (int) (sr * 0.25));
        std::vector<float> others ((size_t) n);

        for (int i = 0; i < kNumSlots; ++i)
        {
            if (! pv.present[(size_t) i]) continue;
            for (int k = 0; k < n; ++k)
                others[(size_t) k] = mix[(size_t) k] - (pv.audible[(size_t) i] ? pv.layer[(size_t) i][(size_t) k] : 0.0f);
            pv.corr[(size_t) i] = kf::correlation (pv.layer[(size_t) i], others, cn);
        }

        float drawPeak = 0.0f;
        int last = 0;

        for (int k = 0; k < n; ++k)
        {
            float m = std::fabs (pv.sum[(size_t) k]);
            for (int i = 0; i < kNumSlots; ++i)
                if (pv.present[(size_t) i]) m = std::max (m, std::fabs (pv.layer[(size_t) i][(size_t) k]));
            drawPeak = std::max (drawPeak, m);
            if (m > 0.002f) last = k;
        }

        pv.drawPeak = drawPeak;
        pv.shown = std::min (n, std::max ((int) (sr * 0.12), (int) ((double) last * 1.08) + 64));

        kf::computeSpectrum (pv.sum, sr, kSpecPts, pv.specSum);
        for (int i = 0; i < kNumSlots; ++i)
            if (pv.present[(size_t) i])
                kf::computeSpectrum (pv.layer[(size_t) i], sr, kSpecPts, pv.specLayer[(size_t) i]);
    }

    preview = std::move (pv);
}

bool KickForgeAudioProcessor::exportKick (const juce::File& destination)
{
    const double sr = currentSampleRate > 0.0 ? currentSampleRate : 44100.0;
    auto e = std::make_unique<Engine> (*this, false);
    juce::AudioBuffer<float> sum;

    if (! renderOffline (*e, sr, 4.0, sum, nullptr))
        return false;

    const int n = sum.getNumSamples();
    const int fade = std::min (256, n);

    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < fade; ++i)
            sum.getWritePointer (ch)[n - 1 - i] *= (float) i / (float) fade;

    destination.deleteFile();
    std::unique_ptr<juce::FileOutputStream> stream (destination.createOutputStream());

    if (stream == nullptr)
        return false;

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (wav.createWriterFor (stream.get(), sr, 2, 24, {}, 0));

    if (writer == nullptr)
        return false;

    stream.release();
    writer->writeFromAudioSampleBuffer (sum, 0, n);
    return true;
}

juce::AudioProcessorEditor* KickForgeAudioProcessor::createEditor()
{
    return new KickForgeAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new KickForgeAudioProcessor();
}
