# TotalMix Access: notes for Claude

## Renaming channels

### OSC cannot rename (answered 4 December 2026)

TotalMix FX ignores channel names sent to it. Tested on a Fireface UFX+ against Playbacks "MA 41/42": a string sent to `/2/trackname`, `/1/trackname4` or `/1/trackname` got no reply, and the name stayed the same. TotalMix FX did not crash. RME's OSC table also lists `trackname` only as text TotalMix FX sends out. `tools/rename-test.ps1` was written for this question and is kept for other interfaces and TotalMix FX versions.

### How Rename Channel works instead

Mixer > Rename Channel (F2) edits a Quick Workspace file and has TotalMix FX load it (`/loadQuickWorkspace`). See `src/core/Workspace.h` and `MainFrame::renameChannel`.

- Quick Workspace slot N is `%LOCALAPPDATA%\TotalMixFX\preset<N>.tmws`. The slot names are `PresetName<N>` entries in `rme.totalmix.preferences.xml` in the same folder. TotalMix FX writes its own state file (`last.<device>.xml`) only when it closes, so that file is never current.
- Workspace (.tmws) and snapshot (.tmss) files are text. Each mono channel has a `<val e="Name NN" v="..."/>` entry in the device's `<Inputs>`, `<Playbacks>` and `<Outputs>` sections, where NN is the channel number minus 1 (the `/setBankStart` numbering). An empty value means TotalMix FX's default name. Names are at most 11 characters. A .tmws has several top-level elements, so it is not well-formed XML: edit it as text.
- The channel number comes from Voice > Learn Channel Names. Learned names are not saved between sessions.
- Loading a workspace brings back the whole mix saved in it, so the user must save the current setup to the Quick Workspace first. The app refuses if the workspace's names for learned channels differ from what TotalMix FX shows.
- Loading a workspace moves TotalMix FX's remote view to the Inputs row. Afterwards the app puts back the row, the bank, the Channel Settings channel and the focus.

## Control surface (Mackie Control)

The surface connects to TotalMix Access, not to TotalMix FX (decided 10 December 2026). TotalMix FX keeps
a separate position for its Mackie Control remote and never reports it, so with the surface on TotalMix FX
the app could not say which channel a fader is on. TotalMix FX also ignores fader touch. So the app opens
the surface's MIDI ports (WinMM, `src/app/MidiPort_msw.cpp`) and drives OSC page 1. The protocol and
mapping are in `src/core/Mackie.h` (tested in `tests/Tests.cpp`); `MainFrame` supplies navigation, speech
and the page switch.

- It must support a Mackie Control Universal and a Behringer X-Touch. Development uses vSurface (`..\vsurface`)
  on the loopMIDI ports MCU2DAW / DAW2MCU.
- Changes made from the surface are confirmed by the surface itself when TotalMix FX answers, under the
  OSC address as the announcement key. The app's own announcement of the same change uses that key too,
  so only one is spoken. Without this, a change just after a row or bank change was silent, because the
  app's quiet period hides TotalMix FX's page refresh.
- `tools/surface-test.py` tests it end to end. `TOTALMIX_SPEECH_LOG=<file>` logs every announcement.
- An Arturia BeatStep Pro is a second model (`Model::BeatStepPro`, tested on the user's unit 10 December 2026;
  what it sends is in the comment at the top of `Mackie.h`). Its bottom knobs ignore pitch bend sent back, so
  they are used as relative; its pads come on a second input (`SurfaceLink::pads`); nothing is ever sent to it,
  so its sequencers are not disturbed. On this PC Windows MIDI Services lets two programs open one MIDI input.
  `tools/midi-monitor.py` logs what a device sends.
- Any number of surfaces (decided 10 December 2026: a shared view). Each is a `MainFrame::SurfaceLink` with its own
  `Surface`, ports and retries; all get the same OSC and drive the same page-1 bank, row and submix. Giving each
  its own view would need one TotalMix FX OSC remote per surface; the user may want that later, as a per-surface
  option.
- Surface ports are only ever chosen by the user in TotalMix > Control Surfaces and saved; never pick them
  automatically (decided 10 December 2026). The user has two BeatStep Pros, normally on a MIDI interface whose
  ports they name. The BeatStep Pro sends Mackie Control only over USB, never over DIN MIDI (the user knows this
  for a fact), so they connect them to the interface's USB host ports. The Mackie and pads inputs may still be
  chosen as one port (`SurfaceLink::padsOnMain`), in case an interface merges them.
- Help mode (shift twice: Shift on a Mackie Control, pad 8 on the BeatStep Pro): controls say what they do and
  change nothing. The user wanted the BeatStep Pro's own Shift for it, but Shift is invisible: it sends nothing
  alone, does not change what knobs or pads send, and Shift + a step button sends nothing at all. They chose
  to keep the pad 8 double tap (10 December 2026).
- Changes made from a surface are spoken once the control has been still for 1 second
  (`MainFrame::kSurfaceSettleMs`, via `ChangeAnnouncer::post`'s settleMs), not the usual 0.5: knobs turned a
  click at a time gave a stream of speech. The user found 1 second "pretty much there".
- BeatStep Pro pads: the bottom row sends CC 40-47; the top row sends 48-55 out of the box, which clashes with
  the transport (Record 50, Stop 51, Play 54), so the app expects the user to set it to CC 102-109 (channel 1,
  Gate) in MIDI Control Center. The README gives the settings.
- Trying things without an RME interface: run `tools/fake-totalmix.py` (UDP 7002 in, 9001 out) and give the app
  settings with the `<Layout>` that `fake-totalmix.py --layout` prints, or it tries to learn submix names on
  pages the fake lacks. Back up and restore the user's settings.xml around such a session.
- On the user's mioXL USB host port (checked 11 December 2026), a BeatStep Pro's Mackie Control (knob pitch bend)
  comes on "2- BeatStep 2" and its pads on "2- BeatStep 1": two separate ports, not merged.
- Not yet tested (as of 10 December 2026): the top-row pads after the user reconfigures them, and any surface with
  the real TotalMix FX.

## Building

- Portable only, no installer (the owner's decision, 31 December 2026; the Inno Setup script was removed).
- The program is one file (the owner's request, 31 December 2026): static wxWidgets (`x64-windows-static` in
  `vcpkg_installed`), static C++ runtime, and NVDA's controller client as a resource. Settings are still in
  `%APPDATA%\TotalMixAccess`.
- Testing without touching the owner's mix: the real TotalMix FX is often running and uses ports 7002 and 9001. Run
  `tools/fake-totalmix.py --ports 17002 19001` and start the app with the environment variable TOTALMIX_SETTINGS naming
  a settings file of its own with those ports.

## Volume as a list instead of a slider (31 December 2026)

- JAWS reads a Windows slider as a percentage unless the user installs the app's JAWS files. Volumes
  and pan are now lists of values on Windows (`src/app/ValueList.h`); macOS keeps the sliders, which VoiceOver
  reads properly. The other values followed on the local branch more-value-controls, see below.
- Typing in the list is ignored on purpose: the first character of "-20" would jump to another level in a live mix.
- The owner tried the Mixer strips' Volume with JAWS, without the JAWS files, on 31 December 2026: all good. Pan as a
  slider read a percentage first, so it became a list. Tried in the single-file program the same day: all good.
- Ctrl+Delete (the owner's request): TotalMix FX has no OSC message for defaults, so the app only knows volume 0 dB
  and pan centre, which are what a double click sets in TotalMix FX. Main out is left out for safety.

## Level meters, clipping and distortion (measured 11 December 2026)

- TotalMix FX sends level meters only as numbers 0 to 1 (`/1/level3Left`), never with a `Val` display string,
  even while values move. A channel at full scale reads exactly 1.0; below that the values come in steps of
  about 0.024. The dB scale is not known, so the clipping check gives percentages of the meter. The noise
  check and Ctrl+Shift+L use the `Val` strings when they come and the meter numbers otherwise: then any meter
  movement counts as noise and levels are given as a percentage of the meter (fixed 12 December 2026).
- `src/core/ClipCheck.h` holds the clipping report, the live warning (`LiveWatch`) and the distortion test's
  plan and diagnosis; `CommandSequencer::startClipScan` and `startDistortionTest` drive TotalMix FX. On page 1
  the Inputs and Playbacks faders are the levels sent to the selected submix; the Outputs faders are the
  outputs' own.
- The distortion test changes the user's live mix. It must always put the faders back, also when cancelled
  (`CommandSequencer::cancel` runs `distRestore` instead of stopping), and goes back from the last bank via the
  first bank, because the last bank can overlap the one before.
- The user's case: the 3rd Wave output clipped because Gemini (U) was at +5.5 dB in its submix (fixed by
  setting it to -6 dB). The distortion they still heard came from the Sea Legs pedal, found by the step test;
  lowering the send to it did not help.
- Not yet tried with the real TotalMix FX: the three Mixer menu commands as built, and how JAWS reads their
  dialogs.

## Speaking in the background (added 11 December 2026)

Screen readers ignore UIA notifications from background windows, so while no window of the app is in the
foreground, `a11y::announce` (`src/app/Announce_msw.cpp`) calls JAWS's `FreedomSci.JawsApi` `SayString` late-bound
(64-bit `FSAPI.dll` is registered on this PC), after trying NVDA's controller client (`third_party/nvda-controller-client`,
LGPL, a resource of the program, loaded from a temporary copy). Nothing is spoken off the user's desktop (lock
screen, UAC). On macOS, `Accessibility_mac.mm` asks VoiceOver through AppleScript while `[NSApp isActive]` is false;
`Info.plist.in` has `NSAppleEventsUsageDescription`. The user chose to have everything spoken in the background (View >
Speak in the Background, on by default). Not yet heard working with JAWS or NVDA, and the macOS code has never been
compiled (no Mac here).

## F1 help and focus (2026-12-22)

F1 help was not read by JAWS: the dialog focused the web view's outer window before its page had loaded, and the later SetFocus did nothing, so focus never entered the page. The page-loaded handler in src/app/ContextHelp.cpp now passes the focus on, and the web view is named after the help topic. The same fix was confirmed with JAWS in another program. In this app it is still to be checked with a screen reader.

## The help's cache folder (2026-12-28)

- The web view that shows the F1 help keeps a cache on Windows. addWebView in src/app/ContextHelp.cpp puts it in the temporary
  folder (`%TEMP%\<program name> help`), because the program is portable. Before, it was `%LOCALAPPDATA%\<program name>`.
  The cache can be deleted at any time while the program is closed.

## What a screen reader says when the F1 help opens (2026-12-28)

- The first h1 heading has the focus. It gets it as the page opens and again half a second later, as a screen reader that is
  still loading the page misses the first one. The script in `pageHtml` does this; a key or click in between cancels it.
- The window is just called "Help", and the web view and the page have no title of their own. They all used to have the
  topic as their title, and JAWS read it several times before the heading. Don't give them titles again.
- Confirmed with JAWS in another program with the same code; not yet heard in this one.

## Copy Submix (31 December 2026)

- Mixer > Copy Submix and Undo Copy Submix: `CommandSequencer::startSubmixCopy` and `startSubmixUndo`, `src/app/CopySubmixDialog.*`.
  TotalMix FX has Copy and Mirror for submixes only in its own mouse menus; its OSC table has neither.
- The owner tried it with the real TotalMix FX and JAWS on 31 December 2026: all good. Not tried with fader groups on.
- Mixer > Mirror Submix and Remove Mirror: `MainFrame::changeMirror`, `src/app/MirrorSubmixDialog.*`, `workspace::setMirror`
  and `removeMirror`. The format was learned on 31 December 2026 from two real mirrors set in TotalMix FX (Phones 1 of
  Speakers, Phones 2 of Phones 1), saved and compared:
  - The following output's "Mirror To NN" entries in Outputs (both channels of a stereo output) hold the followed output's
    channel index + 2: 2 for Speakers (index 0), 10 for Phones 1 (index 8). 0 is no mirror.
  - Each entry has nine values: the current state, then (so it seems) the eight snapshots. Only the first may be changed.
  - TotalMix FX also copies the mix: "Slider DD SS", "Pan DD SS" and "Group Flags DD SS" of the first channel only. DD is the
    output + 2, SS the source: inputs, then playbacks, then the output's own volume, which stays. Entries "00" seem to
    belong to the selected output and are left alone.
  - Applied to the "before" files, setMirror gives the same entries as TotalMix FX, apart from the selected output and 00.
  - The owner tried it with the real TotalMix FX on 31 December 2026: the mirrors work well. Not tested: what loading a
    snapshot does to a mirror.

## Every value as a list on Windows (31 December 2026)

- No sliders are left on Windows. `src/core/ValueScale.*` has the range, step, unit and default of every Lin and Freq value.
  Ranges: RME's Fireface UFX+ manual, TotalMix FX chapters. Defaults: a workspace file, where all untouched channels and
  unused presets agree. RME does not document that a double click there sets the same.
- `ParamControl::settle` compares the list with TotalMix FX's value and text once it has been silent for 150 ms: it relabels the
  current item, speaks if the value the user chose was not taken, and drops a range that does not fit. Input gains:
  `GainLearner` picks the one range that fits what was received.
- Tested against the simulated TotalMix FX, which has pages 2 to 4 for this; its echo delay has another range on purpose.
  The owner tried it with the real TotalMix FX and JAWS, without any JAWS files, the same day: all good. So the JAWS
  files (the folder `jaws`) were removed; 5f24fe6 is the last commit that has them.

## Releases

- For a new version: change it in `CMakeLists.txt` (project VERSION) and `MainFrame.cpp` (SetVersion), and rewrite `RELEASE-NOTES.md`,
  which becomes the text of the GitHub release. The owner reads the notes first. Then a manual run of the Release workflow as a
  trial, as macOS cannot be built or tested on the Windows machines, and only then the tag `v<version>`, which publishes.
- `third_party/LICENCES.txt` is shown by Help > Licences. It lists what is linked into the Windows program (wxWidgets and the
  libraries it uses). Bring it up to date when a library is added or updated.
- 0.4.0 was prepared on 31 December 2026 on the branch release-0.4.0. The owner tried the Windows version with JAWS and read the
  release notes: all good. The trial build
  worked for Windows and macOS, and the tag v0.4.0 followed the same day. Still to do: try the Mac version with VoiceOver.
