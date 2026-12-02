KICKFORGE v3.3.1  -  UPDATE AND QUICK GUIDE
===========================================

This file contains everything of v3.2 (additions and fixes) plus the changes below.

FIXED IN 3.3.1
--------------
 - The buttons of the layer strips (solo, mute, random, folder, init ...) did not react
   in the Electrical theme: the window re-arranged itself in the middle of the click and
   the click was lost. Fixed. Pressing a button of the layer that is already open also no
   longer rebuilds the layer panel and the effect rack.

NEW IN 3.3
----------
 - Master sub cut per layer: every SAMPLE layer has a switch "Uses master sub cut"
   (layer tab, next to Pitch mode). On = the master Sub cut fader cuts this layer
   (that is how it always worked), off = this layer ignores the master sub cut.
   Oscillator layers are never cut by it.
 - Theme folder: Preset menu > Theme > "Open the theme folder". Put .kftheme files in
   there, then Preset menu > Theme > "Reload themes" and pick the theme. The folder
   lives next to your preset folder (Documents\KickForge\Themes unless you chose
   another preset folder). The built-in themes are written there as examples and
   THEMES.txt explains the file format. To get a new theme, ask Claude and drag
   the file in. (If you ask in a new chat, attach THEMES.txt or any .kftheme file
   from that folder, so the exact format is known.)
 - Themes can now change much more than colours: where the parts of the plugin sit
   (a layout tree), the look of the volume faders and the symbol next to the name.
 - New theme "Electrical": all lights in shades of blue, layer strips in a row along
   the bottom, effects on top, layer / modulation / matrix tabs on the left of the
   middle, visualizer on the right, animated lightning-bolt volume faders and a
   thunderbolt next to the KickForge name. The window can still be stretched.

UPDATE (about 20 minutes, browser only)
---------------------------------------
1. Unzip this file.
2. Open your GitHub repo > "Add file" > "Upload files".
3. Drag these two things from the unzipped folder into the browser:
     - the folder  "Source"
     - the file    "CMakeLists.txt"
   (Do NOT upload the hidden ".github" folder; your workflow stays as it is.)
   Files with the same name are replaced, new ones are added (Theme.h and LayoutSolver.h are new).
4. "Commit changes". The build starts by itself.
5. Actions tab > newest run > "Artifacts" > download KickForge-Windows.
6. CLOSE YOUR DAW, copy KickForge.vst3 over the old one in
   C:\Program Files\Common Files\VST3\  and rescan plugins.

If the build turns red: download the "build-log" artifact (or copy the red
error text from the failed "Build" step) and send it to Claude.
Patches saved with v3.0 and v3.1 still load. Modulator drawings are converted to
the new breakpoint format. Oscillator layers no longer have a Root note: an
old patch with an oscillator that used a Root other than C2 sounds different.

FIXED IN 3.2 (already in the version before)
---------------------------------------------
 1. Drawing in the modulator editor only worked when you started outside the frame
    (an invisible label covered the drawing area). Gone with the new editor.
 2. Effect tabs could not be dragged from right to left. Fixed.
 3. After about 9 effects the tabs overlapped the "+" and "FX presets" buttons.
    They now get narrower and show short names.
 4. Delay low / high cut now shape the echoes (they did not before).
 5. Modulation that reaches zero is now true silence.
 6. Convolver: equal-power mix (no jump in loudness), settings stay when the
    impulse response is replaced.
 7. Phaser and flanger at 0 Hz stand still (the minimum used to be 0.02 Hz).
 8. Layer "Init" empties the whole layer including the new settings, and asks
    for a second click instead of showing a popup menu.
 9. Oscillator layers: no Root note (it made the pitch jump when modulated),
    the global Sub cut no longer cuts oscillators, the oscillator is louder
    (+1.9 dB) and has a Boost knob.

NEW IN 3.2  (ADDITIONS)
-----------------------
Modulation
  Breakpoint editor   Click empty space = new point, drag points, drag the little
                      diamond between two points to bend the curve. Hold SHIFT to
                      snap to the grid. Double-click a point = delete it (or select
                      it and press Delete). "Draw" = freehand drawing. "Shapes",
                      Smooth, Invert, Copy and Paste buttons; right-click = menu.
                      Copy / Paste go through the clipboard, so shapes also move
                      between modulators, patches and plugin windows.
  16 macros           Macro chips 1-16 (a macro bank shows all 16 knobs). Each one
                      is a host parameter and answers to MIDI CC 20-35.
  Matrix tab          Every modulation route of the patch in one list: change the
                      source or target, set the amount, Add / Scale, live bar,
                      remove. "+ New route" builds a route from two menus.
  Modulating modulation  Drop a modulator on the AMOUNT slider of a route (in the
                      knob menu or the Matrix) and it modulates that amount.
                      Modulator settings (rate, length ...) can be targets too.
  Randomise triggers  "Randomise", "Full random" and every layer's dice are
                      targets: when a modulator or macro rises over 50 % the action
                      fires once. Lock FX (master strip) keeps the master effects
                      out of randomising.
  Drag onto tabs      While dragging a modulator, rest it for a moment over a tab,
                      a layer, the master strip or an effect tab and that one opens,
                      so you can drop it on a knob in the same drag.
Layers and sound
  Oscillator          Octave knob, Boost (up to +24 dB), Fade out, no Root note
                      (it sits on C2 or follows the played note), band-limited saw
                      and square (no more aliasing whistle on high notes).
  Gate                Per layer "Stops with the note", and a master Gate with its own
                      release: sounds stop when the MIDI note is released.
  Time stretch        Stretch (WSOLA) mode has Grain and Search knobs.
  Start / end         Drag the bar between the two blue markers to move start and
                      end together.
  Favourite folders   Each layer has a list of folders (button in the layer strip):
                      tick sub-folders of the main folder, add any folder, load a
                      random sample from one. Randomise picks from the list.
Effects
  Utility             Gain, pan, width, mono, invert left / right.
  Special filter      Comb +, Comb -, Allpass cascade, Formant (vowels), Resonator.
  EQ                  Q 0.1 - 40, gain +/- 30 dB, low / high cut 20 Hz - 20 kHz up
                      to 96 dB per octave (wheel over a cut node = slope). Hover or
                      drag a node: frequency, NOTE name, gain and Q are shown. Every
                      frequency knob can show the note; typing "A0" or "c#2" works (note names as on the Root note knob: C3 = middle C).
                      Right-click empty space = display range (12 / 18 / 30 dB).
  Transient           Speed, Release, Smooth, Mix, Output.
  Distortion          Pre high-pass and output level.
  OTT                 Down / up threshold, down / up ratio, attack, release.
  Convolver           Drop an impulse response anywhere on the panel (or use the
                      button). Start, End trim, Stretch, Fade out and Reverse edit
                      it live; the picture shows the result. A new file keeps these
                      settings.
Workflow
  Undo / Redo         Buttons in the header, Ctrl+Z and Ctrl+Y.
  Themes              Preset menu > Theme: Legacy (the old look), Midnight,
                      Graphite, Daylight, Electrical, and any theme in your theme folder.
  Preset folder       Preset menu > "Open the preset folder" / "Choose another".
  Host automation     Right-click any knob > "Assign to the next free automation
                      slot". The 64 slots appear in your DAW as "Auto 1: ..." and
                      can be automated there. Macros are host parameters as well.
  Keys                Delete = remove the selected effect, Alt+Left / Alt+Right =
                      move it. (Needs the plugin window to have keyboard focus.)

QUICK GUIDE
-----------
Header      Presets: < name > browses patches, Save stores one, "Init" (click twice)
            resets the whole patch. "..." next to Randomise = what randomising
            touches. Randomise = each layer stays in its own folders, Full random =
            whole main folder. Locked layers (Lock button) are never changed.
Layers      Click a layer to edit it. Per layer: Rnd (dice), M, S, Lock, Inv, Key,
            Init (click twice), folder list, volume. Drop a sample onto a layer.
Layer tab   Source: Sample or Oscillator. Drag the two blue markers on the waveform.
Modulation  12 breakpoint modulators + 16 macros. DRAG a chip onto ANY knob to route
            it. Right-click a knob: reset, edit its modulation, host automation.
Effects     Bottom rack (per layer, click "Master" for the master rack). "+" adds an
            effect (up to 16), drag tabs to reorder, click the dot to switch on / off,
            right-click for remove / duplicate / change type.
Knobs       SHIFT while dragging = fine control. Double-click resets.
            Type values: C4, F#2, 1.5k, 20 ms, 50 %.   C3 = middle C = MIDI 60.
