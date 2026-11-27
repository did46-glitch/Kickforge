#pragma once

#include "ModPanel.h"

namespace ui
{
constexpr int kTargetIdBase = 1000;   // menu item id = parameter index + this
constexpr int kSourceIdBase = 100;    // menu item id = source index + this

//==============================================================================
// Menus that let you pick any modulation source / any parameter as a target
inline void buildSourceMenu (juce::PopupMenu& root)
{
    juce::PopupMenu mods, macros;
    for (int s = 0; s < kf::kMods; ++s) mods.addItem (kSourceIdBase + s, "Modulator " + juce::String (s + 1));
    for (int s = kf::kMods; s < kf::kSources; ++s) macros.addItem (kSourceIdBase + s, "Macro " + juce::String (s - kf::kMods + 1));
    root.addSubMenu ("Modulators", mods);
    root.addSubMenu ("Macros", macros);
}

inline void buildTargetMenu (juce::PopupMenu& root, KickForgeAudioProcessor& proc)
{
    auto addIdx = [&proc] (juce::PopupMenu& m, int idx)
    {
        if (const auto* pi = proc.info (idx)) m.addItem (kTargetIdBase + idx, pi->name);
    };

    auto addRack = [&proc, &addIdx] (juce::PopupMenu& m, int scope)
    {
        int n = 0;
        for (const auto& sv : proc.getRack (scope))
        {
            juce::PopupMenu sub;
            const auto& ti = kf::fxInfo (sv.type);
            for (int k = 0; k < ti.n; ++k) addIdx (sub, kf::slotIdx (scope, sv.id, k));
            addIdx (sub, kf::slotIdx (scope, sv.id, kf::kOnK));
            m.addSubMenu (juce::String (++n) + ". " + ti.name, sub);
        }

        if (n == 0) m.addItem (1, "(no effects)", false, false);
    };

    for (int l = 0; l < kNumSlots; ++l)
    {
        juce::PopupMenu layer, fx;
        for (int p = 0; p < kf::LP_TOTAL; ++p) addIdx (layer, kf::layerIdx (l, p));
        addRack (fx, l);
        layer.addSeparator();
        layer.addSubMenu ("Effects of this layer", fx);
        root.addSubMenu ("Layer " + juce::String (l + 1), layer);
    }

    juce::PopupMenu master, mods, glob, routes;
    addRack (master, kNumSlots);
    root.addSubMenu ("Master effects", master);

    for (int m = 0; m < kf::kMods; ++m)
    {
        juce::PopupMenu sub;
        for (int p = 0; p < kf::MP_COUNT; ++p) addIdx (sub, kf::modIdx (m, p));
        mods.addSubMenu ("Modulator " + juce::String (m + 1), sub);
    }

    root.addSubMenu ("Modulator settings", mods);

    for (int g = 0; g < kf::GP_COUNT; ++g) addIdx (glob, kf::globIdx (g));
    root.addSubMenu ("Global", glob);

    int count = 0;
    for (int r = 0; r < kf::kMaxRoutes; ++r)
        if (proc.store.routes[r].src.load() >= 0 && proc.store.routes[r].target.load() >= 0)
        {
            routes.addItem (kTargetIdBase + kf::routeAmtIdx (r), "Route " + juce::String (r + 1) + " amount  ("
                            + sourceName (proc.store.routes[r].src.load()) + " > " + juce::String (kf::targetName (proc.store, proc.store.routes[r].target.load())) + ")");
            ++count;
        }

    if (count == 0) routes.addItem (1, "(no routes yet)", false, false);
    root.addSubMenu ("Route amounts (modulate a modulation)", routes);
}

//==============================================================================
class MatrixRow : public juce::Component
{
public:
    MatrixRow (KickForgeAudioProcessor& p, int r, std::function<void()> changed)
        : proc (p), route (r), onChange (std::move (changed)),
          amount (p, kf::routeAmtIdx (r), "", sourceColour (p.store.routes[r].src.load()), true)
    {
        const int src = proc.store.routes[r].src.load(), tg = proc.store.routes[r].target.load();

        srcBtn.setButtonText (sourceName (src));
        srcBtn.setColour (juce::TextButton::textColourOffId, sourceColour (src));
        srcBtn.onClick = [this] { pickSource(); };
        addAndMakeVisible (srcBtn);

        tgtBtn.setButtonText (juce::String (kf::targetName (proc.store, tg)));
        tgtBtn.onClick = [this] { pickTarget(); };
        addAndMakeVisible (tgtBtn);

        amount.onRouted = [this] { if (onChange) onChange(); };
        addAndMakeVisible (amount);

        mode.setButtonText (proc.store.routes[r].mode.load() == 0 ? "Add" : "Scale");
        mode.onClick = [this]
        {
            auto& m = proc.store.routes[route].mode;
            m.store (1 - m.load());
            mode.setButtonText (m.load() == 0 ? "Add" : "Scale");
            ++proc.store.version;
        };
        addAndMakeVisible (mode);

        remove.setButtonText ("x");
        remove.onClick = [this] { proc.removeRoute (route); if (onChange) onChange(); };
        addAndMakeVisible (remove);
    }

    void paint (juce::Graphics& g) override
    {
        const auto live = proc.store.routes[route].live.load();
        auto r = liveArea.toFloat().reduced (0.0f, 9.0f);
        g.setColour (ink.withAlpha (0.08f));
        g.fillRoundedRectangle (r, 3.0f);
        const float mid = r.getCentreX();
        g.setColour (sourceColour (proc.store.routes[route].src.load()));
        const float w = std::fabs (live) * r.getWidth() * 0.5f;
        g.fillRoundedRectangle (live >= 0.0f ? juce::Rectangle<float> (mid, r.getY(), w, r.getHeight()) : juce::Rectangle<float> (mid - w, r.getY(), w, r.getHeight()), 3.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (2, 1);
        remove.setBounds (r.removeFromRight (24));   r.removeFromRight (4);
        liveArea = r.removeFromRight (56);           r.removeFromRight (4);
        mode.setBounds (r.removeFromRight (54));     r.removeFromRight (6);
        srcBtn.setBounds (r.removeFromLeft (96));    r.removeFromLeft (6);
        tgtBtn.setBounds (r.removeFromLeft (std::min (260, r.getWidth() / 2)));
        r.removeFromLeft (6);
        amount.setBounds (r);
    }

private:
    void pickSource()
    {
        juce::PopupMenu m;
        buildSourceMenu (m);
        juce::Component::SafePointer<MatrixRow> safe (this);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&srcBtn), [safe] (int r)
        {
            if (safe == nullptr || r < kSourceIdBase || r >= kSourceIdBase + kf::kSources) return;
            safe->proc.retargetRoute (safe->route, r - kSourceIdBase, safe->proc.store.routes[safe->route].target.load());
            if (safe->onChange) safe->onChange();
        });
    }

    void pickTarget()
    {
        juce::PopupMenu m;
        buildTargetMenu (m, proc);
        juce::Component::SafePointer<MatrixRow> safe (this);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&tgtBtn), [safe] (int r)
        {
            if (safe == nullptr || r < kTargetIdBase) return;
            safe->proc.retargetRoute (safe->route, safe->proc.store.routes[safe->route].src.load(), r - kTargetIdBase);
            if (safe->onChange) safe->onChange();
        });
    }

    KickForgeAudioProcessor& proc;
    int route;
    std::function<void()> onChange;
    juce::TextButton srcBtn, tgtBtn, mode, remove;
    PKnob amount;
    juce::Rectangle<int> liveArea;
};

//==============================================================================
// The Matrix tab: all modulation routes of the patch in one list, including routes that modulate other routes
class MatrixPanel : public juce::Component, public Tickable
{
public:
    explicit MatrixPanel (KickForgeAudioProcessor& p) : proc (p)
    {
        addBtn.setButtonText ("+ New route");
        addBtn.onClick = [this] { addRouteFlow(); };
        addAndMakeVisible (addBtn);

        filter.addItem ("All sources", 1);
        for (int s = 0; s < kf::kMods; ++s) filter.addItem ("Modulator " + juce::String (s + 1), 2 + s);
        for (int s = kf::kMods; s < kf::kSources; ++s) filter.addItem ("Macro " + juce::String (s - kf::kMods + 1), 2 + s);
        filter.setSelectedId (1, juce::dontSendNotification);
        filter.onChange = [this] { rebuild(); };
        addAndMakeVisible (filter);

        clearBtn.setButtonText ("Remove all");
        clearBtn.onClick = [this]
        {
            if (! confirmClear) { confirmClear = true; clearBtn.setButtonText ("Sure? Click again"); return; }
            confirmClear = false;
            clearBtn.setButtonText ("Remove all");
            for (int r = 0; r < kf::kMaxRoutes; ++r) if (visibleRoute (r)) proc.removeRoute (r);
            rebuild();
        };
        addAndMakeVisible (clearBtn);

        info.setFont (juce::Font (12.0f, juce::Font::plain));
        info.setColour (juce::Label::textColourId, textLo);
        info.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (info);

        view.setScrollBarsShown (true, false);
        addAndMakeVisible (view);
        rebuild();
    }

    void tick() override
    {
        if (signature() != lastSig) rebuild();

        for (auto* row : rows) row->repaint();

        if (confirmClear && ++confirmTicks > 90) { confirmClear = false; confirmTicks = 0; clearBtn.setButtonText ("Remove all"); }
        if (! confirmClear) confirmTicks = 0;
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), modern ? 14.0f : 10.0f);

        if (rows.empty())
        {
            g.setColour (textLo);
            g.setFont (13.0f);
            g.drawText ("No modulation routes yet. Drag a modulator or macro onto any knob, or press + New route.",
                        getLocalBounds().reduced (20, 60), juce::Justification::centred);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto top = r.removeFromTop (26);
        addBtn.setBounds (top.removeFromLeft (110));   top.removeFromLeft (8);
        filter.setBounds (top.removeFromLeft (140));   top.removeFromLeft (8);
        clearBtn.setBounds (top.removeFromLeft (120)); top.removeFromLeft (10);
        info.setBounds (top);
        r.removeFromTop (6);
        view.setBounds (r);
        layoutRows();
    }

private:
    bool visibleRoute (int r) const
    {
        const auto& rt = proc.store.routes[r];
        if (rt.src.load() < 0 || rt.target.load() < 0) return false;
        const int f = filter.getSelectedId();
        return f <= 1 || rt.src.load() == f - 2;
    }

    std::vector<int> signature() const
    {
        std::vector<int> sig;
        for (int r = 0; r < kf::kMaxRoutes; ++r)
        {
            const auto& rt = proc.store.routes[r];
            sig.push_back (rt.src.load()); sig.push_back (rt.target.load());
        }

        sig.push_back (filter.getSelectedId());
        return sig;
    }

    void rebuild()
    {
        lastSig = signature();
        view.setViewedComponent (nullptr, false);
        rows.clear();
        rowOwner.clear();       // every row callback goes through callAsync, so nothing is destroyed while it runs
        holder = std::make_unique<juce::Component>();

        juce::Component::SafePointer<MatrixPanel> safe (this);
        int count = 0;

        for (int r = 0; r < kf::kMaxRoutes; ++r)
            if (visibleRoute (r))
            {
                auto row = std::make_unique<MatrixRow> (proc, r, [safe]
                {
                    juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->rebuild(); });
                });

                holder->addAndMakeVisible (*row);
                rows.push_back (row.get());
                rowOwner.push_back (std::move (row));
                ++count;
            }

        view.setViewedComponent (holder.get(), false);
        info.setText (juce::String (count) + (count == 1 ? " route" : " routes") + "   (the amount of a route can be modulated too: drop a modulator on its slider)", juce::dontSendNotification);
        layoutRows();
        repaint();
    }

    void layoutRows()
    {
        if (holder == nullptr) return;
        const int w = std::max (300, view.getMaximumVisibleWidth());
        int y = 0;
        for (auto* row : rows) { row->setBounds (0, y, w, 30); y += 32; }
        holder->setSize (w, std::max (y, 10));
    }

    KickForgeAudioProcessor& proc;
    juce::TextButton addBtn, clearBtn;
    juce::ComboBox filter;
    juce::Label info;
    juce::Viewport view;
    std::unique_ptr<juce::Component> holder;
    std::vector<std::unique_ptr<MatrixRow>> rowOwner;
    std::vector<MatrixRow*> rows;
    std::vector<int> lastSig;
    bool confirmClear = false;
    int confirmTicks = 0;

    void addRouteFlow()
    {
        juce::PopupMenu m;
        buildSourceMenu (m);
        juce::Component::SafePointer<MatrixPanel> safe (this);

        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addBtn), [safe] (int r)
        {
            if (safe == nullptr || r < kSourceIdBase || r >= kSourceIdBase + kf::kSources) return;
            const int src = r - kSourceIdBase;

            juce::PopupMenu t;
            buildTargetMenu (t, safe->proc);
            t.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&safe->addBtn), [safe, src] (int r2)
            {
                if (safe == nullptr || r2 < kTargetIdBase) return;
                const int idx = r2 - kTargetIdBase;
                const bool scale = idx < kf::kSlotBase && (idx - kf::kLayerBase) % kf::kLayerStride == kf::LP_AMP;
                safe->proc.addRoute (src, idx, scale ? 1 : 0, scale ? 1.0f : 0.5f);
            });
        });
    }
};

} // namespace ui
