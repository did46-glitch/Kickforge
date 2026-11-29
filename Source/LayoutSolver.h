#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// Layout of the plugin window as a tree. Themes describe where the parts of the plugin go,
// this file works out the rectangles. It has no JUCE in it, so it can be tested on its own.
namespace kf
{
struct LRect
{
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
};

struct LayoutNode
{
    // containers: "row" (children side by side), "column" (children stacked)
    // parts:      "header", "viz", "fx", "strips", "master", "tabs", "layer", "mod", "matrix", "spacer"
    std::string type;
    double size = -1.0;                 // fixed size along the parent's direction (pixels at 100 %); below 0 = share by weight
    double weight = 1.0;
    double minSize = 0.0, maxSize = 100000.0;
    double gap = 8.0;                   // between the children of a container
    double pad = 0.0;                   // inside a container
    std::string orientation = "vertical";   // "strips": "vertical" (a column) or "horizontal" (a row)
    bool master = true;                 // "strips": the master strip joins the layer strips
    std::string bar = "top";            // "tabs": the tab buttons at the "top" or "bottom"
    std::vector<std::string> tabs;      // "tabs": which panels share the area ("layer", "mod", "matrix")
    std::vector<LayoutNode> children;

    bool isContainer() const { return type == "row" || type == "column"; }
};

struct Placed
{
    const LayoutNode* node = nullptr;
    LRect r;
};

namespace layout_detail
{
inline int clampInt (double v, double lo, double hi) { return (int) std::lround (std::min (std::max (v, lo), hi)); }

// Splits 'total' pixels between the children: fixed sizes first, the rest by weight, always within min / max.
inline std::vector<int> splitMain (const std::vector<LayoutNode>& kids, int total, int gap)
{
    const int n = (int) kids.size();
    std::vector<int> out ((size_t) n, 0);
    if (n == 0) return out;

    const int avail = std::max (0, total - gap * (n - 1));
    std::vector<double> want ((size_t) n, 0.0);
    std::vector<char> fixedFlag ((size_t) n, 0);
    double fixedSum = 0.0, weightSum = 0.0;

    for (int i = 0; i < n; ++i)
    {
        const auto& k = kids[(size_t) i];
        if (k.size >= 0.0)
        {
            fixedFlag[(size_t) i] = 1;
            want[(size_t) i] = std::min (std::max (k.size, k.minSize), k.maxSize);
            fixedSum += want[(size_t) i];
        }
        else
        {
            weightSum += std::max (0.0001, k.weight);
        }
    }

    // not enough room: shrink the fixed ones together and give the weighted ones nothing
    if (fixedSum > (double) avail && fixedSum > 0.0)
    {
        const double s = (double) avail / fixedSum;
        for (int i = 0; i < n; ++i) if (fixedFlag[(size_t) i]) want[(size_t) i] *= s;
        fixedSum = (double) avail;
    }

    double remaining = std::max (0.0, (double) avail - fixedSum);
    std::vector<char> done (fixedFlag);

    // weighted children: share the rest, respecting min / max; a few passes settle the clamped ones
    for (int pass = 0; pass < 4; ++pass)
    {
        double w = 0.0;
        for (int i = 0; i < n; ++i) if (! done[(size_t) i]) w += std::max (0.0001, kids[(size_t) i].weight);
        if (w <= 0.0) break;

        bool clamped = false;
        for (int i = 0; i < n; ++i)
        {
            if (done[(size_t) i]) continue;
            const auto& k = kids[(size_t) i];
            const double share = remaining * std::max (0.0001, k.weight) / w;
            const double c = std::min (std::max (share, k.minSize), k.maxSize);
            want[(size_t) i] = c;

            if (c != share)
            {
                done[(size_t) i] = 1;
                remaining = std::max (0.0, remaining - c);
                clamped = true;
                break;   // start the next pass with the new remainder
            }
        }

        if (! clamped) break;
    }

    // whole pixels that add up exactly (the last child takes the rounding rest)
    int used = 0;
    for (int i = 0; i < n; ++i)
    {
        int v = (int) std::lround (want[(size_t) i]);
        if (i == n - 1) v = std::max (0, avail - used);
        v = std::max (0, std::min (v, avail - used));
        out[(size_t) i] = v;
        used += v;
    }

    return out;
}
} // namespace layout_detail

inline void solveLayout (const LayoutNode& n, LRect r, std::vector<Placed>& out, int depth = 0)
{
    if (r.w < 0) r.w = 0;
    if (r.h < 0) r.h = 0;

    if (! n.isContainer() || depth > 10)
    {
        out.push_back ({ &n, r });
        return;
    }

    const int pad = (int) std::lround (std::max (0.0, n.pad));
    const int gap = (int) std::lround (std::max (0.0, n.gap));
    LRect inner { r.x + pad, r.y + pad, std::max (0, r.w - 2 * pad), std::max (0, r.h - 2 * pad) };
    const bool horiz = n.type == "row";
    const auto sizes = layout_detail::splitMain (n.children, horiz ? inner.w : inner.h, gap);
    int pos = horiz ? inner.x : inner.y;

    for (size_t i = 0; i < n.children.size(); ++i)
    {
        const int at = std::min (pos, horiz ? inner.right() : inner.bottom());   // parts that got no room sit at the edge, not outside
        const LRect cr = horiz ? LRect { at, inner.y, sizes[i], inner.h } : LRect { inner.x, at, inner.w, sizes[i] };
        solveLayout (n.children[i], cr, out, depth + 1);
        pos += sizes[i] + gap;
    }
}

// Where the six layer strips (and the master strip) go inside a "strips" part.
// Vertical: layers share the height, the master strip sits at the bottom (84 px). Horizontal: side by side, master 1.5 times as wide.
inline std::vector<LRect> stripRects (const LayoutNode& n, LRect r, int layers, LRect* masterOut)
{
    std::vector<LRect> out;
    const bool horiz = n.orientation == "horizontal";
    const int gap = 6;
    if (masterOut != nullptr) *masterOut = LRect();

    if (horiz)
    {
        const double units = (double) layers + (n.master ? 1.5 : 0.0);
        const double avail = std::max (0.0, (double) r.w - (double) gap * (double) (layers + (n.master ? 1 : 0) - 1));
        double x = (double) r.x;

        for (int i = 0; i < layers; ++i)
        {
            const int x0 = (int) std::lround (x), x1 = (int) std::lround (x + avail / units);
            out.push_back ({ x0, r.y, std::max (0, x1 - x0), r.h });
            x += avail / units + gap;
        }

        if (n.master && masterOut != nullptr)
        {
            const int x0 = (int) std::lround (x);
            *masterOut = { x0, r.y, std::max (0, r.right() - x0), r.h };
        }
    }
    else
    {
        int top = r.y, bottom = r.bottom();

        if (n.master && masterOut != nullptr)
        {
            const int mh = std::min (84, std::max (0, r.h / 3));
            *masterOut = { r.x, bottom - mh, r.w, mh };
            bottom -= mh + gap;
        }

        const int avail = std::max (0, bottom - top - gap * (layers - 1));
        const int sh = avail / std::max (1, layers);

        for (int i = 0; i < layers; ++i)
        {
            out.push_back ({ r.x, top, r.w, sh });
            top += sh + gap;
        }
    }

    return out;
}
} // namespace kf
