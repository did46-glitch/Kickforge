#pragma once

#include "LayerPanels.h"

namespace ui
{
//==============================================================================
// A modulation source. Click to edit, drag onto any knob (or onto a tab) to route it.
class ModChip : public juce::Component
{
public:
    std::function<void (int)> onClick;
    bool selected = false;

    ModChip (KickForgeAudioProcessor& p, int s) : proc (p), src (s) {}
    int source() const { return src; }

    void paint (juce::Graphics& g) override
    {
        const auto b = getLocalBounds().toFloat().reduced (1.5f);
        const auto col = sourceColour (src);
        const auto routes = proc.routesForSource (src);

        g.setColour (selected ? col.withAlpha (0.22f) : panel2);
        g.fillRoundedRectangle (b, modern ? 7.0f : 6.0f);

        if (selected)
        {
            g.setColour (col);
            g.drawRoundedRectangle (b, modern ? 7.0f : 6.0f, 1.3f);
        }

        float live = 0.0f;
        if (! routes.empty()) live = std::fabs (proc.store.routes[routes.front()].live.load());

        g.setColour (col.withAlpha (0.25f + 0.75f * kf::clamp01 (live)));
        g.fillEllipse (b.getX() + 5.0f, b.getCentreY() - 4.0f, 8.0f, 8.0f);

        const int number = src < kf::kMods ? src + 1 : src - kf::kMods + 1;
        g.setColour (selected ? textHi : textLo);
        g.setFont (juce::Font (12.0f, juce::Font::bold));
        g.drawText (juce::String (number), b.withTrimmedLeft (16.0f).toNearestInt(), juce::Justification::centredLeft);

        if (! routes.empty())
        {
            g.setColour (col);
            g.setFont (juce::Font (10.0f, juce::Font::bold));
            g.drawText (juce::String ((int) routes.size()), b.toNearestInt().withTrimmedRight (4), juce::Justification::centredRight);
        }
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        dragging = false;
        if (onClick) onClick (src);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragging || e.getDistanceFromDragStart() < 6) return;
        dragging = true;

        if (auto* dc = juce::DragAndDropContainer::findParentDragContainerFor (this))
            dc->startDragging (juce::String ("mod:") + juce::String (src), this);
    }

private:
    KickForgeAudioProcessor& proc;
    int src;
    bool dragging = false;
};

//==============================================================================
// Breakpoint editor: click empty space to add a point, drag points, drag the small diamond between
// two points to bend the curve. Hold Shift to snap to the grid. Double-click a point to delete it.
// "Draw" mode switches to freehand drawing.
class BreakpointEditor : public juce::Component
{
public:
    explicit BreakpointEditor (KickForgeAudioProcessor& p) : proc (p)
    {
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
        setWantsKeyboardFocus (true);
        pts = proc.getShapePts (0);
    }

    void setMod (int m)
    {
        mod = m;
        sel = -1;
        pts = proc.getShapePts (mod);
        repaint();
    }

    void setDrawMode (bool d) { drawMode = d; repaint(); }
    bool isDrawMode() const { return drawMode; }

    void tick()
    {
        if (dragKind == 0)
        {
            auto fresh = proc.getShapePts (mod);
            if (! samePoints (fresh, pts)) { pts = std::move (fresh); if (sel >= (int) pts.size()) sel = -1; repaint(); }
        }

        const float t = proc.getPlayheadSeconds();
        if (t >= 0.0f || lastT >= 0.0f) repaint();
        lastT = t;
    }

    void paint (juce::Graphics& g) override
    {
        const auto col = sourceColour (mod);
        const auto b = getLocalBounds().toFloat();
        g.setColour (panel2.darker (0.35f));
        g.fillRoundedRectangle (b, modern ? 10.0f : 8.0f);
        area = b.reduced (10.0f, 8.0f);

        // grid: 16 columns, 8 rows (the snap positions), stronger every 4th
        for (int i = 1; i < 16; ++i)
        {
            g.setColour (ink.withAlpha (i % 4 == 0 ? 0.07f : 0.03f));
            g.drawVerticalLine ((int) (area.getX() + area.getWidth() * (float) i / 16.0f), area.getY(), area.getBottom());
        }

        for (int i = 1; i < 8; ++i)
        {
            g.setColour (ink.withAlpha (i == 4 ? 0.08f : 0.035f));
            g.drawHorizontalLine ((int) (area.getY() + area.getHeight() * (float) i / 8.0f), area.getX(), area.getRight());
        }

        float table[kf::kShapeN];
        kf::renderShape (pts, table);

        juce::Path line, fill;
        for (int i = 0; i < kf::kShapeN; ++i)
        {
            const float x = area.getX() + area.getWidth() * (float) i / (float) (kf::kShapeN - 1);
            const float y = area.getBottom() - table[i] * area.getHeight();

            if (i == 0) { line.startNewSubPath (x, y); fill.startNewSubPath (x, area.getBottom()); fill.lineTo (x, y); }
            else { line.lineTo (x, y); fill.lineTo (x, y); }
        }

        fill.lineTo (area.getRight(), area.getBottom());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (col.withAlpha (0.30f), 0.0f, area.getY(), col.withAlpha (0.0f), 0.0f, area.getBottom(), false));
        g.fillPath (fill);
        g.setColour (col.brighter (0.4f));
        g.strokePath (line, juce::PathStrokeType (2.2f));

        if (! drawMode)
        {
            // curve handles (small diamonds) and points
            for (int i = 0; i + 1 < (int) pts.size(); ++i)
            {
                if (std::fabs (pts[(size_t) i + 1].y - pts[(size_t) i].y) < 0.02f) continue;
                const auto h = curveHandle (i);
                juce::Path d;
                d.addQuadrilateral (h.x, h.y - 4.5f, h.x + 4.5f, h.y, h.x, h.y + 4.5f, h.x - 4.5f, h.y);
                g.setColour (i == hoverSeg || (dragKind == 2 && seg == i) ? col.brighter (0.6f) : col.withAlpha (0.55f));
                g.fillPath (d);
            }

            for (int i = 0; i < (int) pts.size(); ++i)
            {
                const auto p = toScreen (pts[(size_t) i]);
                const bool lit = i == sel || i == hoverPt;
                const float r = lit ? 6.5f : 5.0f;
                g.setColour (col.withAlpha (lit ? 0.35f : 0.18f));
                g.fillEllipse (p.x - r - 3.0f, p.y - r - 3.0f, (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);
                g.setColour (lit ? textHi : col.brighter (0.5f));
                g.fillEllipse (p.x - r, p.y - r, r * 2.0f, r * 2.0f);
                g.setColour (bg);
                g.fillEllipse (p.x - r + 2.5f, p.y - r + 2.5f, (r - 2.5f) * 2.0f, (r - 2.5f) * 2.0f);
            }
        }
        else
        {
            g.setColour (textLo);
            g.setFont (11.0f);
            g.drawText ("Draw mode: drag to draw the shape freehand", b.reduced (10.0f, 4.0f).toNearestInt(), juce::Justification::topRight);
        }

        const float t = proc.getPlayheadSeconds();
        if (t >= 0.0f)
        {
            const int type = (int) std::lround (proc.getReal (kf::modIdx (mod, kf::MP_TYPE)));
            const double delay = (double) proc.getReal (kf::modIdx (mod, kf::MP_DELAY)) * 0.001;
            double u = -1.0;

            if (type == 0)
            {
                u = ((double) t - delay) / std::max (0.005, (double) proc.getReal (kf::modIdx (mod, kf::MP_TIME)) * 0.001);
            }
            else if (type == 1)
            {
                const bool sync = proc.getReal (kf::modIdx (mod, kf::MP_SYNC)) > 0.5f;
                const double hz = sync ? proc.getBpm() / 60.0 / (double) kf::kDivBeats[juce::jlimit (0, 11, (int) std::lround (proc.getReal (kf::modIdx (mod, kf::MP_DIV))))]
                                       : (double) proc.getReal (kf::modIdx (mod, kf::MP_RATE));
                u = ((double) t - delay) * hz;
                u -= std::floor (u);
            }

            if (u >= 0.0)
            {
                const float px = area.getX() + (float) std::min (1.0, u) * area.getWidth();
                g.setColour (ink.withAlpha (0.85f));
                g.drawLine (px, area.getY(), px, area.getBottom(), 1.5f);
            }
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        if (drawMode) return;
        const int hp = hitPoint (e.position), hs = hp < 0 ? hitCurve (e.position) : -1;
        if (hp != hoverPt || hs != hoverSeg) { hoverPt = hp; hoverSeg = hs; repaint(); }
    }

    void mouseExit (const juce::MouseEvent&) override { hoverPt = hoverSeg = -1; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        dragKind = 0;
        pts = proc.getShapePts (mod);

        const int hp = drawMode ? -1 : hitPoint (e.position);

        if (e.mods.isPopupMenu()) { showMenu (hp); return; }

        if (drawMode)
        {
            dragKind = 3;
            kf::renderShape (pts, drawTable);
            lastIdx = -1;
            paintAt (e.position);
            return;
        }

        if (hp >= 0)
        {
            sel = hp;
            dragKind = 1;
            repaint();
            return;
        }

        const int hs = hitCurve (e.position);

        if (hs >= 0)
        {
            seg = hs;
            dragKind = 2;
            return;
        }

        // empty space: add a point there
        if (pts.size() >= 64 || ! area.contains (e.position)) return;

        float x = xToU (e.position.x), y = yToV (e.position.y);
        if (e.mods.isShiftDown()) { x = std::round (x * 16.0f) / 16.0f; y = std::round (y * 8.0f) / 8.0f; }
        x = juce::jlimit (0.003f, 0.997f, x);

        size_t at = 0;
        while (at < pts.size() && pts[at].x < x) ++at;
        if (at == 0 || at >= pts.size()) return;

        kf::ShapePt np;
        np.x = x;
        np.y = kf::clamp01 (y);
        pts.insert (pts.begin() + (long) at, np);
        sel = (int) at;
        dragKind = 1;
        proc.setShapePts (mod, pts);
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu()) return;

        if (dragKind == 1 && sel >= 0 && sel < (int) pts.size())
        {
            float x = xToU (e.position.x), y = yToV (e.position.y);
            if (e.mods.isShiftDown()) { x = std::round (x * 16.0f) / 16.0f; y = std::round (y * 8.0f) / 8.0f; }

            auto& p = pts[(size_t) sel];
            p.y = kf::clamp01 (y);

            if (sel == 0) p.x = 0.0f;
            else if (sel == (int) pts.size() - 1) p.x = 1.0f;
            else p.x = juce::jlimit (pts[(size_t) sel - 1].x + 0.002f, pts[(size_t) sel + 1].x - 0.002f, x);

            proc.setShapePts (mod, pts);
            repaint();
        }
        else if (dragKind == 2 && seg >= 0 && seg + 1 < (int) pts.size())
        {
            const auto& a = pts[(size_t) seg];
            const auto& b = pts[(size_t) seg + 1];
            const float dy = b.y - a.y;

            if (std::fabs (dy) >= 0.02f)
            {
                float v = yToV (e.position.y);
                if (e.mods.isShiftDown()) v = std::round (v * 8.0f) / 8.0f;

                // pick the curvature that makes the curve pass through the dragged height at the middle
                const float f = juce::jlimit (0.02f, 0.98f, (v - a.y) / dy);
                const float c = f < 0.5f ? (std::log (f) / std::log (0.5f) - 1.0f) / 5.0f
                                         : -((std::log (1.0f - f) / std::log (0.5f) - 1.0f) / 5.0f);
                pts[(size_t) seg].c = juce::jlimit (-1.0f, 1.0f, c);
                proc.setShapePts (mod, pts);
                repaint();
            }
        }
        else if (dragKind == 3)
        {
            paintAt (e.position);
        }
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        dragKind = 0;
        lastIdx = -1;
        pts = proc.getShapePts (mod);
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (drawMode) return;

        const int hp = hitPoint (e.position);
        if (hp > 0 && hp < (int) pts.size() - 1) { removePoint (hp); return; }

        const int hs = hitCurve (e.position);
        if (hs >= 0) { pts[(size_t) hs].c = 0.0f; proc.setShapePts (mod, pts); repaint(); }
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if ((k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey) && sel > 0 && sel < (int) pts.size() - 1)
        {
            removePoint (sel);
            return true;
        }

        return false;
    }

    void showMenu (int onPoint = -1)
    {
        juce::PopupMenu m;
        static const char* names[9] = { "Sine", "Triangle", "Saw up", "Saw down", "Decay", "Square", "Flat", "Attack + decay", "Random steps" };

        if (onPoint > 0 && onPoint < (int) pts.size() - 1)
        {
            m.addItem (30, "Delete this point");
            m.addSeparator();
        }

        for (int i = 0; i < 9; ++i) m.addItem (i + 1, names[i]);
        m.addSeparator();
        m.addItem (20, "Smooth the curve");
        m.addItem (21, "Invert");
        m.addItem (22, "Reverse");
        m.addItem (23, "Copy shape");
        m.addItem (24, "Paste shape", proc.hasShapeClip());
        m.addItem (25, "Freehand draw mode", true, drawMode);

        juce::Component::SafePointer<BreakpointEditor> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options(), [safe, onPoint] (int r)
        {
            if (safe == nullptr || r <= 0) return;
            if (r <= 9) safe->proc.shapePreset (safe->mod, r - 1);
            else if (r == 20) safe->proc.smoothShape (safe->mod);
            else if (r == 21) safe->invert();
            else if (r == 22) safe->reverse();
            else if (r == 23) safe->proc.copyShape (safe->mod);
            else if (r == 24) safe->proc.pasteShape (safe->mod);
            else if (r == 25) safe->setDrawMode (! safe->drawMode);
            else if (r == 30) { safe->pts = safe->proc.getShapePts (safe->mod); safe->removePoint (onPoint); }
            safe->pts = safe->proc.getShapePts (safe->mod);
            safe->repaint();
        });
    }

    void invert()
    {
        pts = proc.getShapePts (mod);
        for (auto& p : pts) p.y = 1.0f - p.y;
        proc.setShapePts (mod, pts);
    }

    // plays the shape backwards (curvature flips because every segment is traversed the other way)
    void reverse()
    {
        const auto old = proc.getShapePts (mod);
        const int n = (int) old.size();
        std::vector<kf::ShapePt> out;

        for (int j = 0; j < n; ++j)
        {
            kf::ShapePt p;
            p.x = 1.0f - old[(size_t) (n - 1 - j)].x;
            p.y = old[(size_t) (n - 1 - j)].y;
            p.c = j < n - 1 ? -old[(size_t) (n - 2 - j)].c : 0.0f;
            out.push_back (p);
        }

        proc.setShapePts (mod, out);
    }

private:
    static bool samePoints (const std::vector<kf::ShapePt>& a, const std::vector<kf::ShapePt>& b)
    {
        if (a.size() != b.size()) return false;

        for (size_t i = 0; i < a.size(); ++i)
            if (std::fabs (a[i].x - b[i].x) > 1.0e-6f || std::fabs (a[i].y - b[i].y) > 1.0e-6f || std::fabs (a[i].c - b[i].c) > 1.0e-6f)
                return false;

        return true;
    }

    juce::Point<float> toScreen (const kf::ShapePt& p) const
    {
        return { area.getX() + p.x * area.getWidth(), area.getBottom() - p.y * area.getHeight() };
    }

    float xToU (float px) const { return kf::clamp01 ((px - area.getX()) / std::max (1.0f, area.getWidth())); }
    float yToV (float py) const { return kf::clamp01 ((area.getBottom() - py) / std::max (1.0f, area.getHeight())); }

    juce::Point<float> curveHandle (int i) const
    {
        const auto& a = pts[(size_t) i];
        const auto& b = pts[(size_t) i + 1];
        const float y = a.y + (b.y - a.y) * kf::curveShape (0.5f, a.c);
        kf::ShapePt mid;
        mid.x = (a.x + b.x) * 0.5f;
        mid.y = y;
        return toScreen (mid);
    }

    int hitPoint (juce::Point<float> p) const
    {
        int best = -1;
        float bd = 9.0f;

        for (int i = 0; i < (int) pts.size(); ++i)
        {
            const float d = toScreen (pts[(size_t) i]).getDistanceFrom (p);
            if (d < bd) { bd = d; best = i; }
        }

        return best;
    }

    int hitCurve (juce::Point<float> p) const
    {
        int best = -1;
        float bd = 8.0f;

        for (int i = 0; i + 1 < (int) pts.size(); ++i)
        {
            if (std::fabs (pts[(size_t) i + 1].y - pts[(size_t) i].y) < 0.02f) continue;
            const float d = curveHandle (i).getDistanceFrom (p);
            if (d < bd) { bd = d; best = i; }
        }

        return best;
    }

    void removePoint (int i)
    {
        if (i <= 0 || i >= (int) pts.size() - 1) return;
        pts.erase (pts.begin() + i);
        sel = -1;
        proc.setShapePts (mod, pts);
        repaint();
    }

    // freehand: write into a 256 step table, then keep only the corner points
    void paintAt (juce::Point<float> p)
    {
        if (area.getWidth() < 2.0f || area.getHeight() < 2.0f) return;

        const int idx = juce::jlimit (0, kf::kShapeN - 1, (int) std::lround ((p.x - area.getX()) / area.getWidth() * (float) (kf::kShapeN - 1)));
        const float v = yToV (p.y);

        if (lastIdx < 0 || idx == lastIdx)
        {
            drawTable[idx] = v;
        }
        else
        {
            const int a = std::min (lastIdx, idx), b = std::max (lastIdx, idx);
            for (int i = a; i <= b; ++i)
                drawTable[i] = lastVal + (v - lastVal) * ((float) (i - lastIdx) / (float) (idx - lastIdx));
        }

        lastIdx = idx;
        lastVal = v;
        pts = kf::tableToPoints (drawTable);
        proc.setShapePts (mod, pts);
        repaint();
    }

    KickForgeAudioProcessor& proc;
    int mod = 0, sel = -1, seg = -1, hoverPt = -1, hoverSeg = -1, dragKind = 0, lastIdx = -1;   // dragKind: 1 point, 2 curve, 3 freehand
    bool drawMode = false;
    float lastVal = 1.0f, lastT = -1.0f;
    float drawTable[kf::kShapeN] = {};
    std::vector<kf::ShapePt> pts;
    juce::Rectangle<float> area;
};

//==============================================================================
class ModPanel : public juce::Component, public Tickable
{
public:
    explicit ModPanel (KickForgeAudioProcessor& p) : proc (p), shape (p)
    {
        for (int s = 0; s < kf::kSources; ++s)
        {
            auto c = std::make_unique<ModChip> (proc, s);
            c->onClick = [this] (int src) { selectSource (src); };
            addAndMakeVisible (*c);
            chips.push_back (std::move (c));
        }

        addAndMakeVisible (shape);

        auto setup = [this] (juce::TextButton& b, const char* text, std::function<void()> fn)
        {
            b.setButtonText (text);
            b.onClick = std::move (fn);
            addAndMakeVisible (b);
        };

        setup (shapesBtn, "Shapes", [this] { shape.showMenu(); });
        setup (drawBtn, "Draw", [this] { shape.setDrawMode (drawBtn.getToggleState()); });
        drawBtn.setClickingTogglesState (true);
        drawBtn.setColour (juce::TextButton::buttonOnColourId, ember);
        setup (smoothBtn, "Smooth", [this] { if (sel < kf::kMods) proc.smoothShape (sel); });
        setup (invertBtn, "Invert", [this] { if (sel < kf::kMods) shape.invert(); });
        setup (copyBtn, "Copy", [this] { if (sel < kf::kMods) proc.copyShape (sel); });
        setup (pasteBtn, "Paste", [this] { if (sel < kf::kMods) proc.pasteShape (sel); });

        info.setFont (juce::Font (12.0f, juce::Font::plain));
        info.setColour (juce::Label::textColourId, textLo);
        info.setJustificationType (juce::Justification::centredLeft);
        info.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (info);

        for (int m = 0; m < kf::kMacros; ++m)
        {
            auto k = std::make_unique<KnobComp> (proc.apvts, "macro" + juce::String (m + 1), "Macro " + juce::String (m + 1), sourceColour (kf::kMods + m), KnobComp::Pct);
            addChildComponent (*k);
            macroKnobs.push_back (std::move (k));
        }

        selectSource (0);
    }

    int selectedSource() const { return sel; }

    void selectSource (int s)
    {
        sel = s;
        for (auto& c : chips) { c->selected = c->source() == s; c->repaint(); }
        if (s < kf::kMods) shape.setMod (s);
        rebuildParams();
        refreshInfo();
    }

    void tick() override
    {
        shape.tick();
        for (auto& c : chips) c->repaint();

        if (sel < kf::kMods && (int) std::lround (proc.getReal (kf::modIdx (sel, kf::MP_TYPE))) != lastType) rebuildParams();
        if (proc.routesForSource (sel) != lastRoutes) refreshInfo();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (panel);
        g.fillRoundedRectangle (getLocalBounds().toFloat(), modern ? 14.0f : 10.0f);

        g.setColour (textLo);
        g.setFont (juce::Font (10.5f, juce::Font::bold));
        g.drawText ("MODULATORS", modsHdr, juce::Justification::centredLeft);
        g.drawText ("MACROS (MIDI CC 20-35)", macrosHdr, juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (10, 8);
        auto left = r.removeFromLeft (180);

        modsHdr = left.removeFromTop (14);
        left.removeFromTop (2);
        for (int s = 0; s < kf::kMods; ++s)
            chips[(size_t) s]->setBounds (left.getX() + (s % 4) * 45, left.getY() + (s / 4) * 30, 43, 28);

        left.removeFromTop (3 * 30 + 6);
        macrosHdr = left.removeFromTop (14);
        left.removeFromTop (2);
        for (int s = kf::kMods; s < kf::kSources; ++s)
            chips[(size_t) s]->setBounds (left.getX() + ((s - kf::kMods) % 4) * 45, left.getY() + ((s - kf::kMods) / 4) * 30, 43, 28);

        r.removeFromLeft (10);
        const bool isMod = sel < kf::kMods;

        for (auto* b : { &shapesBtn, &drawBtn, &smoothBtn, &invertBtn, &copyBtn, &pasteBtn }) b->setVisible (isMod);
        shape.setVisible (isMod);
        for (size_t m = 0; m < macroKnobs.size(); ++m) macroKnobs[m]->setVisible (! isMod);

        if (isMod)
        {
            auto top = r.removeFromTop (24);
            shapesBtn.setBounds (top.removeFromLeft (64)); top.removeFromLeft (4);
            drawBtn.setBounds (top.removeFromLeft (50));   top.removeFromLeft (4);
            smoothBtn.setBounds (top.removeFromLeft (58)); top.removeFromLeft (4);
            invertBtn.setBounds (top.removeFromLeft (54)); top.removeFromLeft (4);
            copyBtn.setBounds (top.removeFromLeft (46));   top.removeFromLeft (4);
            pasteBtn.setBounds (top.removeFromLeft (50));  top.removeFromLeft (10);
            info.setBounds (top);
            r.removeFromTop (4);

            // the settings of the modulator flow into as many rows as the width needs; the knobs shrink a little in a small panel
            std::vector<juce::Rectangle<int>> boxes;
            int needed = 104;
            const float scales[3] = { 1.0f, 0.85f, 0.72f };

            for (float sc : scales)
            {
                boxes.clear();
                int x = 0, y = 0, rowH = 0;

                for (auto& it : items)
                {
                    const float k = it.h >= 60 ? sc : 1.0f;
                    const int w = (int) std::lround ((float) it.w * k), h = (int) std::lround ((float) it.h * k);

                    if (x > 0 && x + w > r.getWidth()) { x = 0; y += rowH + 2; rowH = 0; }
                    boxes.push_back ({ x, y, w, h });
                    x += w + 4;
                    rowH = std::max (rowH, h);
                }

                needed = y + rowH + 4;
                if (needed <= std::max (104, r.getHeight() - 94) || sc == scales[2]) break;
            }

            auto bottom = r.removeFromBottom (needed);
            r.removeFromBottom (4);
            shape.setBounds (r);

            for (size_t i = 0; i < items.size() && i < boxes.size(); ++i)
                items[i].c->setBounds (boxes[i].translated (bottom.getX(), bottom.getY()));
        }
        else
        {
            info.setBounds (r.removeFromTop (24));
            r.removeFromTop (4);
            const int cw = r.getWidth() / 8, chh = std::min (104, (r.getHeight() - 4) / 2);

            for (int m = 0; m < kf::kMacros; ++m)
            {
                macroKnobs[(size_t) m]->setBounds (r.getX() + (m % 8) * cw, r.getY() + (m / 8) * (chh + 4), cw - 4, chh);
                macroKnobs[(size_t) m]->setVisible (true);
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

    void rebuildParams()
    {
        items.clear();
        const auto col = sourceColour (sel);

        if (sel < kf::kMods)
        {
            lastType = (int) std::lround (proc.getReal (kf::modIdx (sel, kf::MP_TYPE)));
            auto P = [this] (int p) { return kf::modIdx (sel, p); };

            add (std::make_unique<LabeledBox> ("Type", std::make_unique<PCombo> (proc, P (kf::MP_TYPE))), 130, 44);

            if (lastType == 0)
            {
                add (std::make_unique<PKnob> (proc, P (kf::MP_TIME), "Length", col), 70, 100);
            }
            else
            {
                add (std::make_unique<LabeledBox> ("", std::make_unique<PToggle> (proc, P (kf::MP_SYNC), "Tempo sync", col)), 100, 44);
                add (std::make_unique<PKnob> (proc, P (kf::MP_RATE), "Rate", col), 70, 100);
                add (std::make_unique<LabeledBox> ("Division", std::make_unique<PCombo> (proc, P (kf::MP_DIV))), 90, 44);
            }

            add (std::make_unique<PKnob> (proc, P (kf::MP_DELAY), "Delay", col), 70, 100);
            add (std::make_unique<PKnob> (proc, P (kf::MP_SMOOTH), "Smooth", col), 70, 100);
            add (std::make_unique<LabeledBox> ("", std::make_unique<PToggle> (proc, P (kf::MP_BIP), "Bipolar", col)), 80, 44);
        }
        else
        {
            lastType = -1;
        }

        resized();
    }

    // what the selected source is doing: which parameters it drives
    void refreshInfo()
    {
        lastRoutes = proc.routesForSource (sel);
        juce::String text;

        if (sel >= kf::kMods)
            text = "Macro " + juce::String (sel - kf::kMods + 1) + ": automate it in your DAW or move it with MIDI CC " + juce::String (20 + sel - kf::kMods)
                   + ". Drag a chip onto any knob to control it.";
        else if (lastRoutes.empty())
            text = "Drag this modulator onto any knob (or onto a tab first, then a knob) to route it.";
        else
        {
            text = "Drives: ";
            int shown = 0;

            for (int r : lastRoutes)
            {
                if (shown == 3) { text << " +" << ((int) lastRoutes.size() - 3) << " more (see Matrix)"; break; }
                if (shown > 0) text << ", ";
                text << juce::String (kf::targetName (proc.store, proc.store.routes[r].target.load()));
                ++shown;
            }
        }

        info.setText (text, juce::dontSendNotification);
        resized();
    }

    KickForgeAudioProcessor& proc;
    BreakpointEditor shape;
    std::vector<std::unique_ptr<ModChip>> chips;
    std::vector<std::unique_ptr<KnobComp>> macroKnobs;
    juce::TextButton shapesBtn, drawBtn, smoothBtn, invertBtn, copyBtn, pasteBtn;
    juce::Label info;
    juce::Rectangle<int> modsHdr, macrosHdr;
    std::vector<Item> items;
    std::vector<int> lastRoutes;
    int sel = 0, lastType = -1;
};

} // namespace ui
