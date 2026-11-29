#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

// Every sound parameter lives in one flat store of normalised (0..1) atomics.
// That makes everything modulatable, saveable and presettable the same way.
namespace kf
{
constexpr int kLayers = 6, kScopes = 7, kMaxSlots = 16, kSlotStride = 32, kOnK = 31;
constexpr int kMods = 12, kMacros = 16, kSources = kMods + kMacros, kShapeN = 256, kMaxRoutes = 64;
constexpr int kLayerStride = 24, kModStride = 12, kLayerExtStride = 16;

enum Fmt { F_PLAIN, F_HZ, F_DB, F_PCT, F_MS, F_RATIO, F_SEMI, F_NOTE, F_CHOICE, F_BOOL, F_INT, F_X };

struct PInfo { const char* name; float mn, mx, def, skew; int fmt; const char* choices; };

constexpr int countChoices (const char* s) { int n = 1; for (; *s; ++s) if (*s == '|') ++n; return n; }
constexpr PInfo PF (const char* n, float mn, float mx, float d, int fmt, float sk = 1.0f) { return { n, mn, mx, d, sk, fmt, nullptr }; }
constexpr PInfo PB (const char* n, float d = 0.0f) { return { n, 0.0f, 1.0f, d, 1.0f, F_BOOL, nullptr }; }
constexpr PInfo PC (const char* n, const char* list, float d = 0.0f) { return { n, 0.0f, (float) (countChoices (list) - 1), d, 1.0f, F_CHOICE, list }; }

inline float clamp01 (float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

inline float toNorm (const PInfo& p, float r)
{
    if (p.fmt == F_BOOL) return r > 0.5f ? 1.0f : 0.0f;
    const float span = p.mx - p.mn;
    if (span <= 0.0f) return 0.0f;
    const float u = clamp01 ((r - p.mn) / span);
    return (p.skew == 1.0f || p.fmt == F_CHOICE) ? u : std::pow (u, p.skew);
}

inline float toReal (const PInfo& p, float n)
{
    n = clamp01 (n);
    if (p.fmt == F_BOOL) return n > 0.5f ? 1.0f : 0.0f;
    const float u = (p.skew == 1.0f || p.fmt == F_CHOICE) ? n : std::pow (n, 1.0f / p.skew);
    const float r = p.mn + u * (p.mx - p.mn);
    return (p.fmt == F_CHOICE || p.fmt == F_INT) ? std::round (r) : r;
}

//==============================================================================
enum LP { LP_LEVEL, LP_AMP, LP_PITCH, LP_MUTE, LP_SOLO, LP_LOCK, LP_KEY, LP_ROOT, LP_INV, LP_PRE, LP_START,
          LP_END, LP_TAIL, LP_HPF, LP_SRC, LP_WAVE, LP_MODE, LP_PAN, LP_LEN, LP_STRETCH, LP_COUNT,
          LP_GRAIN = 24, LP_SEARCH, LP_FADEOUT, LP_GATE, LP_BOOST, LP_OCT, LP_DICE, LP_MSUB, LP_TOTAL };

inline const PInfo kLayerInfo[LP_TOTAL] =
{
    PF ("Level", -60.0f, 6.0f, 0.0f, F_DB),          PF ("Amp", 0.0f, 1.0f, 1.0f, F_PCT),
    PF ("Pitch", -24.0f, 24.0f, 0.0f, F_SEMI),       PB ("Mute"), PB ("Solo"), PB ("Lock"), PB ("Key follow"),
    PF ("Root note", 0.0f, 127.0f, 36.0f, F_NOTE),   PB ("Invert"),
    PF ("Pre-silence", 0.0f, 200.0f, 0.0f, F_MS, 0.5f), PF ("Start", 0.0f, 2000.0f, 0.0f, F_MS, 0.5f),
    PF ("End trim", 0.0f, 2000.0f, 0.0f, F_MS, 0.5f),   PF ("Tail silence", 0.0f, 1000.0f, 0.0f, F_MS, 0.5f),
    PF ("Low cut", 20.0f, 500.0f, 20.0f, F_HZ, 0.4f),
    PC ("Source", "Sample|Oscillator"),
    PC ("Wave", "Sine|Wide sine|Triangle|Saw|Square|Soft square|Parabola"),
    PC ("Pitch mode", "Resample|Stretch (WSOLA)|Granular"),
    PF ("Pan", -1.0f, 1.0f, 0.0f, F_PCT),            PF ("Length", 20.0f, 4000.0f, 500.0f, F_MS, 0.4f),
    PF ("Stretch", 0.25f, 4.0f, 1.0f, F_X, 0.5f),
    PB ("-"), PB ("-"), PB ("-"), PB ("-"),
    PF ("Grain", 20.0f, 200.0f, 46.0f, F_MS), PF ("Search", 2.0f, 30.0f, 13.0f, F_MS), PF ("Fade out", 0.0f, 500.0f, 1.5f, F_MS, 0.4f),
    PB ("Gate with note"), PF ("Boost", 0.0f, 24.0f, 0.0f, F_DB), PF ("Octave", -4.0f, 2.0f, 0.0f, F_INT), PB ("Randomise"),
    PB ("Master sub cut", 1.0f),
};

enum MP { MP_TYPE, MP_TIME, MP_RATE, MP_SYNC, MP_DIV, MP_DELAY, MP_SMOOTH, MP_BIP, MP_COUNT };

inline const PInfo kModInfo[MP_COUNT] =
{
    PC ("Type", "Envelope|LFO (retrigger)|LFO (free)"),
    PF ("Time", 5.0f, 5000.0f, 400.0f, F_MS, 0.4f),   PF ("Rate", 0.05f, 100.0f, 2.0f, F_HZ, 0.35f),
    PB ("Tempo sync"),
    PC ("Division", "4 bars|2 bars|1 bar|1/2|1/4|1/8|1/16|1/32|1/4T|1/8T|1/16T|1/8.", 4.0f),
    PF ("Delay", 0.0f, 500.0f, 0.0f, F_MS, 0.5f),    PF ("Smooth", 0.0f, 1.0f, 0.0f, F_PCT),   PB ("Bipolar"),
};

inline const float kDivBeats[12] = { 16.0f, 8.0f, 4.0f, 2.0f, 1.0f, 0.5f, 0.25f, 0.125f, 0.6666667f, 0.3333333f, 0.1666667f, 0.75f };

enum GP { GP_GLIDE_MODE, GP_GLIDE_MS, GP_SUBCUT, GP_GATE, GP_GATE_REL, GP_LOCKFX, GP_RAND, GP_FULLRAND, GP_COUNT };

inline const PInfo kGlobalInfo[GP_COUNT] =
{
    PC ("Glide", "Off|Legato|Always"),
    PF ("Glide time", 1.0f, 2000.0f, 120.0f, F_MS, 0.4f),
    PF ("Sub cut (all layers)", 20.0f, 300.0f, 20.0f, F_HZ, 0.4f),
    PB ("Gate whole plugin with note"), PF ("Gate release", 1.0f, 500.0f, 40.0f, F_MS, 0.4f),
    PB ("Lock master effects"), PB ("Randomise"), PB ("Full random"),
};

inline const PInfo kRouteInfo = PF ("Amount", -1.0f, 1.0f, 0.0f, F_PCT);

inline const PInfo kOnInfo = PB ("On", 1.0f);

constexpr int kLayerBase = 0;
constexpr int kSlotBase = kLayerBase + kLayers * kLayerStride;
constexpr int kModBase = kSlotBase + kScopes * kMaxSlots * kSlotStride;
constexpr int kGlobalBase = kModBase + kMods * kModStride;
constexpr int kLayerExtBase = kGlobalBase + 16;
constexpr int kRouteBase = kLayerExtBase + kLayers * kLayerExtStride;
constexpr int kNumParams = kRouteBase + kMaxRoutes + 8;

constexpr int layerIdx (int l, int p)
{
    return p < kLayerStride ? kLayerBase + l * kLayerStride + p : kLayerExtBase + l * kLayerExtStride + (p - kLayerStride);
}

constexpr int routeAmtIdx (int r) { return kRouteBase + r; }
constexpr int slotIdx (int scope, int slot, int k) { return kSlotBase + (scope * kMaxSlots + slot) * kSlotStride + k; }
constexpr int modIdx (int m, int p) { return kModBase + m * kModStride + p; }
constexpr int globIdx (int g) { return kGlobalBase + g; }

//==============================================================================
struct Route
{
    std::atomic<int> src { -1 }, target { -1 }, mode { 0 }; // mode: 0 add, 1 scale
    std::atomic<float> amount { 0.0f }, live { 0.0f };
};

struct Store
{
    std::atomic<float> v[kNumParams];
    std::atomic<int> slotType[kScopes][kMaxSlots];
    std::atomic<float> shapes[kMods][kShapeN];
    Route routes[kMaxRoutes];
    std::atomic<int> version { 0 };
    std::atomic<float> fxMeter[kScopes][kMaxSlots][4];

    Store()
    {
        for (auto& a : fxMeter) for (auto& b : a) for (auto& c : b) c.store (0.0f);
        for (auto& a : v) a.store (0.0f);
        for (auto& r : slotType) for (auto& a : r) a.store (-1);
        for (int m = 0; m < kMods; ++m) setShapePreset (m, 4);

        for (int l = 0; l < kLayers; ++l)
            for (int p = 0; p < LP_TOTAL; ++p)
                v[layerIdx (l, p)].store (toNorm (kLayerInfo[p], kLayerInfo[p].def));

        for (int r = 0; r < kMaxRoutes; ++r)
            v[routeAmtIdx (r)].store (toNorm (kRouteInfo, 0.0f));

        for (int m = 0; m < kMods; ++m)
            for (int p = 0; p < MP_COUNT; ++p)
                v[modIdx (m, p)].store (toNorm (kModInfo[p], kModInfo[p].def));

        for (int g = 0; g < GP_COUNT; ++g)
            v[globIdx (g)].store (toNorm (kGlobalInfo[g], kGlobalInfo[g].def));
    }

    float shapeAt (int m, float u) const
    {
        const float p = clamp01 (u) * (float) (kShapeN - 1);
        const int i0 = std::min ((int) p, kShapeN - 2);
        const float f = p - (float) i0;
        return shapes[m][(size_t) i0].load (std::memory_order_relaxed) * (1.0f - f)
             + shapes[m][(size_t) i0 + 1].load (std::memory_order_relaxed) * f;
    }

    // 0 sine, 1 triangle, 2 saw up, 3 saw down, 4 decay, 5 square, 6 flat, 7 attack-decay, 8 random
    void setShapePreset (int m, int preset, unsigned seed = 1)
    {
        unsigned s = seed * 2654435761u + (unsigned) m * 97u + 12345u;
        float held[16];
        for (float& h : held) { s = s * 1664525u + 1013904223u; h = (float) ((s >> 8) & 0xffff) / 65535.0f; }

        for (int i = 0; i < kShapeN; ++i)
        {
            const float u = (float) i / (float) (kShapeN - 1);
            float x = 0.0f;
            switch (preset)
            {
                case 0: x = 0.5f - 0.5f * std::cos (6.2831853f * u); break;
                case 1: x = 1.0f - std::fabs (2.0f * u - 1.0f); break;
                case 2: x = u; break;
                case 3: x = 1.0f - u; break;
                case 4: x = std::exp (-5.0f * u); break;
                case 5: x = u < 0.5f ? 1.0f : 0.0f; break;
                case 6: x = 1.0f; break;
                case 7: x = u < 0.08f ? u / 0.08f : std::exp (-5.0f * (u - 0.08f)); break;
                default: x = held[std::min (15, (int) (u * 16.0f))]; break;
            }
            shapes[m][(size_t) i].store (clamp01 (x), std::memory_order_relaxed);
        }
        ++version;
    }
};

//==============================================================================
// Breakpoint shapes: points with a curvature for the segment that follows each point
struct ShapePt { float x = 0.0f, y = 0.0f, c = 0.0f; };

inline float curveShape (float u, float c)
{
    if (std::fabs (c) < 1.0e-3f) return u;
    const float p = 1.0f + 5.0f * std::fabs (c);
    return c > 0.0f ? std::pow (u, p) : 1.0f - std::pow (1.0f - u, p);
}

inline float shapeValue (const std::vector<ShapePt>& pts, float u)
{
    if (pts.empty()) return 0.0f;
    if (u <= pts.front().x) return pts.front().y;
    if (u >= pts.back().x) return pts.back().y;

    for (size_t i = 0; i + 1 < pts.size(); ++i)
    {
        const auto& a = pts[i];
        const auto& b = pts[i + 1];
        if (u <= b.x)
        {
            if (b.x - a.x < 1.0e-6f) return b.y;
            return a.y + (b.y - a.y) * curveShape ((u - a.x) / (b.x - a.x), a.c);
        }
    }

    return pts.back().y;
}

inline void renderShape (const std::vector<ShapePt>& pts, float* out)
{
    for (int i = 0; i < kShapeN; ++i)
    {
        float y = clamp01 (shapeValue (pts, (float) i / (float) (kShapeN - 1)));
        if (y < 0.0025f) y = 0.0f; // a drawn zero is a true zero
        out[i] = y;
    }
}

inline std::vector<ShapePt> presetPoints (int preset, unsigned seed = 1)
{
    std::vector<ShapePt> p;
    auto add = [&p] (float x, float y, float c = 0.0f) { p.push_back ({ x, y, c }); };

    switch (preset)
    {
        case 0: for (int k = 0; k <= 16; ++k) add ((float) k / 16.0f, 0.5f - 0.5f * std::cos (6.2831853f * (float) k / 16.0f)); break;
        case 1: add (0, 0); add (0.5f, 1); add (1, 0); break;
        case 2: add (0, 0); add (1, 1); break;
        case 3: add (0, 1); add (1, 0); break;
        case 4: add (0, 1, -0.65f); add (1, 0); break;
        case 5: add (0, 1); add (0.5f, 1); add (0.5f, 0); add (1, 0); break;
        case 6: add (0, 1); add (1, 1); break;
        case 7: add (0, 0, 0.5f); add (0.08f, 1, -0.65f); add (1, 0); break;
        default:
        {
            unsigned s = seed * 2654435761u + 12345u;
            for (int k = 0; k < 16; ++k)
            {
                s = s * 1664525u + 1013904223u;
                const float v = (float) ((s >> 8) & 0xffff) / 65535.0f;
                add ((float) k / 16.0f, v);
                add ((float) (k + 1) / 16.0f - 0.0001f, v);
            }
            add (1, p.back().y);
            break;
        }
    }

    return p;
}

// Turns a drawn / old-style table into breakpoints: Ramer-Douglas-Peucker keeps the corners and drops the rest
inline std::vector<ShapePt> tableToPoints (const float* table)
{
    const int n = kShapeN;
    std::vector<char> keep ((size_t) n, 0);
    float tol = 0.004f;

    for (int attempt = 0; attempt < 10; ++attempt)
    {
        std::fill (keep.begin(), keep.end(), (char) 0);
        keep[0] = keep[(size_t) n - 1] = 1;

        std::vector<std::pair<int, int>> todo;
        todo.push_back ({ 0, n - 1 });

        while (! todo.empty())
        {
            const int a = todo.back().first, b = todo.back().second;
            todo.pop_back();

            float worst = 0.0f;
            int wi = -1;

            for (int i = a + 1; i < b; ++i)
            {
                const float t = (float) (i - a) / (float) (b - a);
                const float d = std::fabs (table[i] - (table[a] + (table[b] - table[a]) * t));
                if (d > worst) { worst = d; wi = i; }
            }

            if (wi >= 0 && worst > tol)
            {
                keep[(size_t) wi] = 1;
                todo.push_back ({ a, wi });
                todo.push_back ({ wi, b });
            }
        }

        int count = 0;
        for (char k : keep) count += k;
        if (count <= 64) break;
        tol *= 1.8f;
    }

    std::vector<ShapePt> p;
    for (int i = 0; i < n; ++i)
        if (keep[(size_t) i]) p.push_back ({ (float) i / (float) (n - 1), clamp01 (table[i]), 0.0f });

    return p;
}

inline std::string shapeToString (const std::vector<ShapePt>& pts)
{
    std::string s;
    char buf[64];
    for (const auto& q : pts) { std::snprintf (buf, sizeof (buf), "%.4f,%.4f,%.3f;", (double) q.x, (double) q.y, (double) q.c); s += buf; }
    return s;
}

inline std::vector<ShapePt> shapeFromString (const std::string& s)
{
    std::vector<ShapePt> p;
    size_t pos = 0;
    while (pos < s.size())
    {
        const size_t end = s.find (';', pos);
        if (end == std::string::npos) break;
        float x, y, c;
        if (std::sscanf (s.substr (pos, end - pos).c_str(), "%f,%f,%f", &x, &y, &c) == 3) p.push_back ({ clamp01 (x), clamp01 (y), std::max (-1.0f, std::min (1.0f, c)) });
        pos = end + 1;
    }
    std::sort (p.begin(), p.end(), [] (const ShapePt& a, const ShapePt& b) { return a.x < b.x; });
    return p;
}

} // namespace kf
