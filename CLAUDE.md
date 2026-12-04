# TotalMix Access: notes for Claude

## Open question: can channels be renamed over OSC?

TotalMix Access shows channel names but cannot change them. TotalMix FX sends the names (`/1/trackname1` to `/1/trackname8` for the mixer bank on page 1, `/2/trackname` on page 2, Channel Settings). The app shows them in a read-only field (`src/app/ParamControls.cpp`, the `wxTE_READONLY` text control) and sends nothing back. RME's OSC table lists `trackname` only as text TotalMix FX sends out. Nobody has yet tested whether TotalMix FX accepts a name sent to it.

### The test

`tools/rename-test.ps1` checks this against real hardware. It selects page 2, reads the current channel's name, sends a new name to `/2/trackname` as an OSC string, and reads the name back. If the name changed, it puts the old name back. It prints plain sentences and ends with a line that starts "Result:".

To run it:

1. Close TotalMix Access, because it uses the same listening port.
2. Make sure TotalMix FX has OSC set up as the README describes. It needs Options > Enable OSC Control, and a Remote Controller with port incoming 7001 and port outgoing 9001 that sends to this computer.
3. In TotalMix FX, or with TotalMix Access before closing it, select a channel whose name you don't mind changing for a moment. Page 2 works on the channel selected last.
4. Run `pwsh -File tools\rename-test.ps1`. Options: `-NewName "Vocal"`, `-TotalMixHost 192.168.1.20` if TotalMix FX is on another computer, `-SendPort` and `-ListenPort` if the ports differ, `-Address /1/trackname1` to try the page 1 address instead, and `-WaitMs` to wait longer for replies.

Exit codes: 0 means renaming works, 2 means TotalMix FX kept the old name, 1 means no reply or the port is in use, and 3 means the result was unclear.

The script was checked only against a fake TotalMix FX on this computer (accepting, refusing, and not answering). It has not yet been run against a real interface.

### What to do with the result

- If renaming works: add a Rename command. On Channel Settings, make the name field editable, or add a "Rename channel" menu item (with a keyboard shortcut) that opens a standard text-entry dialog. Send the name to `/2/trackname`. Possibly also add a voice command ("rename input 3 to vocal"). After renaming, the learned channel names for voice need updating.
- If it does not work: OSC cannot rename. The other options are:
  - Rename in TotalMix FX itself, by clicking the channel name or using the name field in the channel's settings panel. This is mouse-driven and probably not screen-reader friendly.
  - Edit a saved TotalMix FX workspace file (.tmws), which holds the channel names, and load it back into TotalMix FX. The file format has not been examined yet. Loading a workspace replaces the whole mixer state, so this is a clumsier route. Look at a real .tmws file before planning this.
