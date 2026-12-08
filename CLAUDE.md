# TotalMix Access: notes for Claude

## Reminder for the computer pcs1 (the one with the UFX+)

If this session runs on pcs1 (`$env:COMPUTERNAME` or `hostname` says PCS1), start your first reply by reminding the user of these, until they say they are done; then remove this section, commit and push:

1. Done on 8 December 2026: the select-all branch built on pcs1 (Visual Studio 18 Community, wxWidgets 3.3.3 with webview already in `vcpkg_installed\`) and the tests passed. Rebuild only if the branch has changed since.
2. Try Edit > Select All on Row (Ctrl+Shift+A) on the Mixer tab, move one fader and listen for the others, then Unselect All on Row (Ctrl+Shift+D). Check the three questions under "Selecting channels" below.
3. Save two Quick Workspace files from `%LOCALAPPDATA%\TotalMixFX` for the fader group question: one with no groups, one with a single fader group of two or three channels (see "Fader groups" below).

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

## Selecting channels: Edit > Select / Unselect All (added 7 December 2026, not yet tried on a UFX+)

Edit > Select All on Row (Ctrl+Shift+A), Select All in Bank (Ctrl+Shift+B), Unselect All on Row (Ctrl+Shift+D) and Unselect All in Bank (Ctrl+Shift+U) press page 1's Select buttons (`/1/select/1/<n>`), which make TotalMix FX's temporary fader group (the manual's "Shift-click on a fader", marked yellow, moving relatively). See `CommandSequencer::startSelection` and `MainFrame::selectChannels`. A row is paged with the bank buttons only, then the bank and page are put back. The fake TotalMix FX in `tests/Tests.cpp` covers it.

Check on the UFX+, because the tests only show what the fake does:

- The app sends Select as an on/off value (0 or 1), as the strip check boxes do, not as a toggle. Strips whose state TotalMix FX reported for the bank are only pressed if they differ; a strip with no reported state gets the value anyway. If TotalMix FX treats a 1 as a toggle, already selected strips would be unselected.
- Whether TotalMix FX sends the Select states when the bank changes.
- Whether a selection on one row is separate from the others (Unselect All on Row clears only the row shown).

## Fader groups (answered 7 December 2026)

- OSC cannot define groups. RME's table has only the on/off switches for Mute, Solo and Fader groups 1 to 4 (page 3, on the FX and Snapshots tab). Defining a group needs the Groups area's Edit button, which has no OSC address.
- RME's Fireface UFX+ manual, section 25.5.2 ("Snapshots - Groups", page 69): 4 groups each of fader, mute and solo. Click Edit, click the group, then "all desired functions for this group have to be activated or selected", then click Edit again. Groups are stored per Workspace and work in all 8 snapshots. Avoid faders at the top or bottom position. Undo restores an overwritten group. Whether the yellow (Select) faders become the group's members is not confirmed.
- Possible next step: define groups by editing a Quick Workspace, as Rename Channel does. The user was asked for two Quick Workspace files from the UFX+ computer, one without groups and one with a single fader group of two or three channels, to find how a .tmws stores groups. Not known yet.

## Building on the development computer

wxWidgets comes from vcpkg in classic mode, in this project's own `vcpkg_installed\` (see the README). Another project, `C:\Users\tim\P\dbt`, uses vcpkg's shared `C:\Users\tim\vcpkg\installed`: never install into it, update vcpkg, re-bootstrap it or run `vcpkg integrate`. On 7 December 2026 `wxwidgets[webview]` (needed by ContextHelp.cpp) was installed with `--classic --x-install-root=<repo>\vcpkg_installed` and `--x-buildtrees-root` / `--x-packages-root` in a temporary folder, so dbt was not affected.
