#pragma once

#include "LayoutSolver.h"
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <memory>
#include <vector>

// Themes: colours, look of a few controls and where the parts of the plugin go.
// A theme is a .kftheme file (JSON). The built-in themes below use exactly the same format.
namespace ui
{
struct Theme
{
    juce::String name { "Legacy" }, author, description;

    juce::Colour bg { 0xff0b0d12 }, panel { 0xff141821 }, panel2 { 0xff1b2130 }, textHi { 0xffe8ecf4 }, textLo { 0xff7d879b },
                 hot { 0xff35e0ff }, ember { 0xffff7a1a }, gold { 0xffffc857 }, ink { 0xffffffff },
                 knobTop { 0xff2a3142 }, knobBot { 0xff171b25 }, btnOff { 0xff252c3b }, warn1 { 0xffff5d5d }, warn2 { 0xffffc857 };

    std::array<juce::Colour, 7> layers { { juce::Colour (0xffff4d6d), juce::Colour (0xffff9f1c), juce::Colour (0xffffd23f), juce::Colour (0xff3ddc97),
                                           juce::Colour (0xff3fa7ff), juce::Colour (0xffb86bff), juce::Colour (0xffe8ecf4) } };
    std::array<juce::Colour, 4> bands { { juce::Colour (0xffff6b6b), juce::Colour (0xff4dd0e1), juce::Colour (0xffffd54f), juce::Colour (0xffa5d6a7) } };

    bool customMods = false;                       // false: the rainbow of the classic themes
    juce::Colour modFrom, modTo, macroFrom, macroTo;

    bool modern = false;                           // flat look
    int fader = 0;                                 // 0 classic slider, 1 lightning bolt
    int logo = 0;                                  // 0 flame, 1 thunderbolt

    std::shared_ptr<kf::LayoutNode> layout;        // empty: the classic arrangement
    bool builtIn = false;
};

//==============================================================================
inline juce::Colour parseColour (const juce::var& v, juce::Colour fallback)
{
    if (! v.isString()) return fallback;

    auto s = v.toString().trim().removeCharacters ("#");
    if (s.length() == 6) s = "ff" + s;
    if (s.length() != 8 || ! s.containsOnly ("0123456789abcdefABCDEF")) return fallback;
    return juce::Colour ((juce::uint32) s.getHexValue32());
}

inline bool parseLayoutNode (const juce::var& v, kf::LayoutNode& n, int depth)
{
    if (! v.isObject() || depth > 8) return false;

    n.type = v.getProperty ("type", juce::var ("")).toString().trim().toLowerCase().toStdString();
    if (n.type.empty()) return false;

    auto num = [&v] (const char* key, double def)
    {
        const auto p = v.getProperty (key, juce::var());
        return (p.isInt() || p.isInt64() || p.isDouble()) ? (double) p : def;
    };

    n.size = num ("size", -1.0);
    n.weight = num ("weight", 1.0);
    n.minSize = num ("min", 0.0);
    n.maxSize = num ("max", 100000.0);
    n.gap = num ("gap", 8.0);
    n.pad = num ("pad", 0.0);
    n.orientation = v.getProperty ("orientation", juce::var ("vertical")).toString().trim().toLowerCase().toStdString();
    n.bar = v.getProperty ("bar", juce::var ("top")).toString().trim().toLowerCase().toStdString();
    if (v.hasProperty ("master")) n.master = (bool) v.getProperty ("master", juce::var (true));

    const auto tabs = v.getProperty ("tabs", juce::var());
    if (tabs.isArray())
        for (int i = 0; i < tabs.size(); ++i)
            n.tabs.push_back (tabs[i].toString().trim().toLowerCase().toStdString());

    const auto kids = v.getProperty ("children", juce::var());
    if (kids.isArray())
        for (int i = 0; i < kids.size(); ++i)
        {
            kf::LayoutNode c;
            if (parseLayoutNode (kids[i], c, depth + 1)) n.children.push_back (std::move (c));
        }

    return true;
}

inline void collectLeaves (const kf::LayoutNode& n, std::vector<std::string>& out)
{
    if (n.isContainer()) { for (const auto& c : n.children) collectLeaves (c, out); }
    else out.push_back (n.type);
}

// A layout is usable when it has the header (the buttons live there) and the layer strips (to pick a layer)
inline bool layoutUsable (const kf::LayoutNode& root)
{
    std::vector<std::string> leaves;
    collectLeaves (root, leaves);
    bool header = false, strips = false;
    for (const auto& l : leaves) { header = header || l == "header"; strips = strips || l == "strips"; }
    return header && strips;
}

inline bool parseTheme (const juce::var& root, Theme& t)
{
    if (! root.isObject()) return false;

    const auto name = root.getProperty ("name", juce::var ("")).toString().trim();
    if (name.isEmpty()) return false;

    t.name = name;
    t.author = root.getProperty ("author", juce::var ("")).toString();
    t.description = root.getProperty ("description", juce::var ("")).toString();

    const auto c = root.getProperty ("colors", juce::var());
    auto col = [&c] (const char* key, juce::Colour d) { return parseColour (c.getProperty (key, juce::var()), d); };

    t.bg = col ("bg", t.bg);           t.panel = col ("panel", t.panel);   t.panel2 = col ("panel2", t.panel2);
    t.textHi = col ("textHi", t.textHi); t.textLo = col ("textLo", t.textLo);
    t.hot = col ("hot", t.hot);        t.ember = col ("ember", t.ember);   t.gold = col ("gold", t.gold);
    t.ink = col ("ink", t.ink);        t.knobTop = col ("knobTop", t.knobTop); t.knobBot = col ("knobBot", t.knobBot);
    t.btnOff = col ("btnOff", t.btnOff); t.warn1 = col ("warn1", t.warn1); t.warn2 = col ("warn2", t.warn2);

    const auto layers = c.getProperty ("layers", juce::var());
    if (layers.isArray() && layers.size() > 0)
        for (int i = 0; i < 7; ++i) t.layers[(size_t) i] = parseColour (layers[i % layers.size()], t.layers[(size_t) i]);

    const auto bands = c.getProperty ("bands", juce::var());
    if (bands.isArray() && bands.size() > 0)
        for (int i = 0; i < 4; ++i) t.bands[(size_t) i] = parseColour (bands[i % bands.size()], t.bands[(size_t) i]);

    const auto mods = c.getProperty ("mods", juce::var()), macros = c.getProperty ("macros", juce::var());
    if (mods.isArray() && mods.size() >= 2 && macros.isArray() && macros.size() >= 2)
    {
        t.customMods = true;
        t.modFrom = parseColour (mods[0], t.hot);     t.modTo = parseColour (mods[mods.size() - 1], t.ember);
        t.macroFrom = parseColour (macros[0], t.gold); t.macroTo = parseColour (macros[macros.size() - 1], t.ember);
    }

    const auto st = root.getProperty ("style", juce::var());
    if (st.isObject())
    {
        if (st.hasProperty ("modern")) t.modern = (bool) st.getProperty ("modern", juce::var (false));
        t.fader = st.getProperty ("fader", juce::var ("classic")).toString().trim().equalsIgnoreCase ("bolt") ? 1 : 0;
        const auto logo = st.getProperty ("logo", juce::var ("flame")).toString().trim().toLowerCase();
        t.logo = (logo == "bolt" || logo == "thunderbolt") ? 1 : 0;
    }

    const auto lay = root.getProperty ("layout", juce::var());
    if (lay.isObject())
    {
        auto node = std::make_shared<kf::LayoutNode>();
        if (parseLayoutNode (lay, *node, 0) && layoutUsable (*node)) t.layout = node;
    }

    return true;
}

inline bool parseThemeText (const juce::String& text, Theme& t)
{
    return parseTheme (juce::JSON::parse (text), t);
}

//==============================================================================
inline const char* const kBuiltInThemes[] =
{
    R"KFT({
  "name": "Legacy",
  "author": "KickForge",
  "description": "The original KickForge look.",
  "colors": {
    "bg": "#0b0d12",
    "panel": "#141821",
    "panel2": "#1b2130",
    "textHi": "#e8ecf4",
    "textLo": "#7d879b",
    "hot": "#35e0ff",
    "ember": "#ff7a1a",
    "gold": "#ffc857",
    "ink": "#ffffff",
    "knobTop": "#2a3142",
    "knobBot": "#171b25",
    "btnOff": "#252c3b",
    "warn1": "#ff5d5d",
    "warn2": "#ffc857",
    "layers": [
      "#ff4d6d",
      "#ff9f1c",
      "#ffd23f",
      "#3ddc97",
      "#3fa7ff",
      "#b86bff",
      "#e8ecf4"
    ],
    "bands": [
      "#ff6b6b",
      "#4dd0e1",
      "#ffd54f",
      "#a5d6a7"
    ]
  },
  "style": {
    "modern": false,
    "fader": "classic",
    "logo": "flame"
  }
})KFT",
    R"KFT({
  "name": "Midnight",
  "author": "KickForge",
  "description": "Cool dark with violet and teal.",
  "colors": {
    "bg": "#0d0f14",
    "panel": "#171a22",
    "panel2": "#222633",
    "textHi": "#eef1f8",
    "textLo": "#8a93a8",
    "hot": "#6ea8ff",
    "ember": "#8b6bff",
    "gold": "#3fe0c0",
    "ink": "#ffffff",
    "knobTop": "#2b3040",
    "knobBot": "#1c202c",
    "btnOff": "#2a2f3f",
    "warn1": "#ff5d5d",
    "warn2": "#ffc857",
    "layers": [
      "#ff4d6d",
      "#ff9f1c",
      "#ffd23f",
      "#3ddc97",
      "#3fa7ff",
      "#b86bff",
      "#e8ecf4"
    ],
    "bands": [
      "#ff6b6b",
      "#4dd0e1",
      "#ffd54f",
      "#a5d6a7"
    ]
  },
  "style": {
    "modern": true,
    "fader": "classic",
    "logo": "flame"
  }
})KFT",
    R"KFT({
  "name": "Graphite",
  "author": "KickForge",
  "description": "Neutral grey with amber.",
  "colors": {
    "bg": "#111112",
    "panel": "#1c1c1f",
    "panel2": "#2a2a2f",
    "textHi": "#f2f2f4",
    "textLo": "#9a9aa3",
    "hot": "#30d158",
    "ember": "#ff9f0a",
    "gold": "#ffd60a",
    "ink": "#ffffff",
    "knobTop": "#35353b",
    "knobBot": "#222226",
    "btnOff": "#303036",
    "warn1": "#ff5d5d",
    "warn2": "#ffc857",
    "layers": [
      "#ff4d6d",
      "#ff9f1c",
      "#ffd23f",
      "#3ddc97",
      "#3fa7ff",
      "#b86bff",
      "#e8ecf4"
    ],
    "bands": [
      "#ff6b6b",
      "#4dd0e1",
      "#ffd54f",
      "#a5d6a7"
    ]
  },
  "style": {
    "modern": true,
    "fader": "classic",
    "logo": "flame"
  }
})KFT",
    R"KFT({
  "name": "Daylight",
  "author": "KickForge",
  "description": "Light theme.",
  "colors": {
    "bg": "#e6e9ef",
    "panel": "#f6f7fa",
    "panel2": "#dde2ea",
    "textHi": "#1b2030",
    "textLo": "#566074",
    "hot": "#0a74e6",
    "ember": "#e65f00",
    "gold": "#c58a00",
    "ink": "#1b2030",
    "knobTop": "#f9fafc",
    "knobBot": "#d5dae3",
    "btnOff": "#d3d9e3",
    "warn1": "#d92d2d",
    "warn2": "#c58a00",
    "layers": [
      "#ff4d6d",
      "#ff9f1c",
      "#ffd23f",
      "#3ddc97",
      "#3fa7ff",
      "#b86bff",
      "#e8ecf4"
    ],
    "bands": [
      "#ff6b6b",
      "#4dd0e1",
      "#ffd54f",
      "#a5d6a7"
    ]
  },
  "style": {
    "modern": true,
    "fader": "classic",
    "logo": "flame"
  }
})KFT",
    R"KFT({
  "name": "Electrical",
  "author": "KickForge",
  "description": "Everything that lights up is a shade of blue. Layer strips along the bottom, effects on top, layer / modulation / matrix on the left, visualizer on the right, lightning-bolt faders and a thunderbolt logo.",
  "colors": {
    "bg": "#030914",
    "panel": "#07111f",
    "panel2": "#0d1d34",
    "textHi": "#e6f6ff",
    "textLo": "#6a8db3",
    "hot": "#35d4ff",
    "ember": "#2d8bff",
    "gold": "#8fe6ff",
    "ink": "#ffffff",
    "knobTop": "#16305a",
    "knobBot": "#091631",
    "btnOff": "#0f2240",
    "warn1": "#d7f4ff",
    "warn2": "#5ab8ff",
    "layers": [
      "#00e5ff",
      "#19c3ff",
      "#2ea2ff",
      "#4a82ff",
      "#2f63f0",
      "#6bb8ff",
      "#b9e6ff"
    ],
    "bands": [
      "#00e5ff",
      "#2ea2ff",
      "#4a82ff",
      "#b9e6ff"
    ],
    "mods": [
      "#00e5ff",
      "#2f63f0"
    ],
    "macros": [
      "#8fe6ff",
      "#3a5dff"
    ]
  },
  "style": {
    "modern": true,
    "fader": "bolt",
    "logo": "bolt"
  },
  "layout": {
    "type": "column",
    "pad": 10,
    "gap": 8,
    "children": [
      {
        "type": "header",
        "size": 54
      },
      {
        "type": "fx",
        "size": 300
      },
      {
        "type": "row",
        "gap": 8,
        "children": [
          {
            "type": "tabs",
            "tabs": [
              "layer",
              "mod",
              "matrix"
            ],
            "weight": 1
          },
          {
            "type": "viz",
            "weight": 1
          }
        ]
      },
      {
        "type": "strips",
        "orientation": "horizontal",
        "master": true,
        "size": 164
      }
    ]
  }
})KFT"
};

inline const char* const kThemeFormatDoc = R"KFT(KICKFORGE THEME FILES
=====================
A theme is a small text file that ends in .kftheme. Put it in the Themes folder
(Preset menu > Theme > Open the theme folder), then Preset menu > Theme > Reload themes
and pick it. The built-in themes are written there too, as examples (Electrical.kftheme
shows a complete one with its own layout).

The file is JSON: double quotes only, no comments, colours as "#RRGGBB" (or "#AARRGGBB").
Everything is optional except "name"; what you leave out stays as in the Legacy theme.

"name"          shown in the menu. A file with the name of a built-in theme replaces it.
"author", "description"   free text.

"colors"
   bg         window background
   panel      boxes and panels            panel2   buttons, sliders, inner boxes
   textHi     main text                   textLo   quiet text
   ember      main accent: active tabs and buttons, selections
   hot        second accent: visualizer, markers, edit handles
   gold       third accent: small highlights
   ink        grid lines and tracks (white on dark themes, dark on light themes)
   knobTop, knobBot   the gradient of the knob caps       btnOff   buttons that are off
   warn1, warn2       stereo phase warning colours
   layers   7 colours: layer 1 to 6 and the master (fewer are repeated)
   bands    4 colours: the EQ bands
   mods     [from, to]   modulators 1 to 12 are blended from the first to the second colour
   macros   [from, to]   the same for macros 1 to 16
            (leave "mods" / "macros" out for the rainbow of the classic themes)

"style"
   "modern": true   flat look (no glow behind the knobs, rounder buttons)
   "fader":  "classic" | "bolt"     the volume faders; "bolt" = animated lightning bolt
   "logo":   "flame" | "bolt"       the animated symbol next to the KickForge name

"layout"   where everything goes (leave it out for the classic arrangement)
   A tree of boxes. A box is one of:
   "row"     children side by side         "column"  children one below the other
             "gap": pixels between the children (default 8), "pad": pixels around them (default 0)
   Every child can have "size" (fixed pixels) or "weight" (share of what is left, default 1),
   and "min" / "max" pixels. The window can be stretched: fixed sizes shrink together when
   there is too little room, weights take the rest.
   The parts (leaves):
   "header"   logo, presets and the main buttons (needed)
   "strips"   the layer strips (needed).  "orientation": "vertical" | "horizontal",
              "master": true | false (the master strip joins them)
   "tabs"     panels that share one area with tab buttons: "tabs": ["layer","mod","matrix"]
              (any of them, in the order of the buttons), "bar": "top" | "bottom"
   "layer", "mod", "matrix"   one of those panels on its own, always visible
   "viz"      the visualizer           "fx"   the effect rack
   "master"   the master strip on its own (only if "strips" has "master": false)
   "spacer"   empty space
   A part that is not in the layout is not shown.

Example (a small theme that only changes colours):
{
  "name": "Ruby",
  "colors": { "bg": "#12060a", "panel": "#1d0b11", "ember": "#ff2d55", "hot": "#ff8aa1" }
}
)KFT";

class ThemeLibrary
{
public:
    static ThemeLibrary& get()
    {
        static ThemeLibrary lib;
        return lib;
    }

    // the built-in themes first, then every .kftheme in the folder (same name = the file replaces the built-in one)
    void reload (const juce::File& folder)
    {
        themes.clear();
        problems.clear();

        for (const char* text : kBuiltInThemes)
        {
            Theme t;
            if (parseThemeText (juce::String::fromUTF8 (text), t)) { t.builtIn = true; themes.push_back (t); }
        }

        if (themes.empty()) themes.push_back (Theme());

        if (folder.isDirectory())
        {
            juce::Array<juce::File> files;
            folder.findChildFiles (files, juce::File::findFiles, false, "*.kftheme");
            std::sort (files.begin(), files.end(), [] (const juce::File& a, const juce::File& b) { return a.getFileName() < b.getFileName(); });

            for (const auto& f : files)
            {
                Theme t;

                if (! parseThemeText (f.loadFileAsString(), t))
                {
                    problems.add (f.getFileName());
                    continue;
                }

                bool replaced = false;
                for (auto& e : themes) if (e.name.equalsIgnoreCase (t.name)) { e = t; replaced = true; }
                if (! replaced) themes.push_back (t);
            }
        }
    }

    // writes the built-in themes and the format description into the folder (files that exist are left alone)
    static void exportExamples (const juce::File& folder)
    {
        if (folder.createDirectory().failed()) return;

        for (const char* text : kBuiltInThemes)
        {
            Theme t;
            const auto s = juce::String::fromUTF8 (text);
            if (! parseThemeText (s, t)) continue;

            const auto f = folder.getChildFile (juce::File::createLegalFileName (t.name) + ".kftheme");
            if (! f.existsAsFile()) f.replaceWithText (s);
        }

        folder.getChildFile ("THEMES.txt").replaceWithText (juce::String::fromUTF8 (kThemeFormatDoc));
    }

    const Theme& find (const juce::String& name) const
    {
        for (const auto& t : themes) if (t.name.equalsIgnoreCase (name)) return t;
        return themes.front();
    }

    const std::vector<Theme>& all() const { return themes; }
    const juce::StringArray& getProblems() const { return problems; }

private:
    ThemeLibrary() { reload (juce::File()); }

    std::vector<Theme> themes;
    juce::StringArray problems;
};

} // namespace ui
