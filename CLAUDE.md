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
