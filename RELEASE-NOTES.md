TotalMix Access is an accessible remote control for RME TotalMix FX, for Windows and macOS.

## New in 0.4.0

**Real values on Windows.** Every setting is now read as its real value, such as "-12.5 dB", "300 ms" or "4.0 to 1", instead of a percentage. The sliders have become lists. Up raises the value, Page Up and Page Down take bigger steps, and Home and End go to the maximum and minimum.

**Reset.** Ctrl+Delete sets volume to 0 dB, pan to the centre and nearly every other setting to TotalMix FX's default. It leaves input gain and Main out alone.

**Copy a submix.** Mixer > Copy Submix copies the mix of one output to another, such as from your speakers to your headphones. The output's own volume stays as it is. Mixer > Undo Copy Submix puts the old mix back.

**Link submixes (Windows).** Mixer > Mirror Submix makes one output follow another output's mix, and each keeps its own volume. Mixer > Remove Mirror ends it. This works through a Quick Workspace, so save your current setup to one first.

**Find problems.** Mixer > Check for Clipping reports which channels clip, and Warn About Clipping says so while you play. Mixer > Find Distortion helps to find which effect return causes distortion. The noise check now also works on devices that send their levels only as numbers.

**Speech in the background.** Clipping warnings, changes from a control surface and finished checks are spoken while another program is in front, through NVDA, JAWS or VoiceOver. View > Speak in the Background turns this off.

**Better help.** Screen readers now read the F1 help as soon as it opens.

**macOS.** Tab now reaches the faders, and VoiceOver reads their names and values, with the name of the channel. The Mac version of 0.4.0 has passed its automatic tests, but nobody has tried it with VoiceOver since the latest changes. If something does not read properly, please report it at https://github.com/RaisedBar/rme-wx/issues.

## Installing on Windows 10 or 11 (64-bit)

Download the `windows-x64` zip, unzip it and run `TotalMixAccess.exe`. There is no installer. The program is that one file, and you can keep it anywhere. To update, close TotalMix Access and replace the old file. Your settings are kept.

**If you use JAWS:** no settings files or scripts are needed any more. If you copied `TotalMixAccess.jcf`, `.jkm`, `.jss` and `.jsb` into your JAWS settings folder for an earlier version, delete them, unless you added something of your own.

## Installing on macOS 11 or later (Apple silicon and Intel)

Download the `macos-universal` zip, unzip it and move `TotalMix Access.app` wherever you like. The app is not notarized, so the first time, Control-click it and choose Open, or run `xattr -dr com.apple.quarantine "TotalMix Access.app"` in Terminal.

The README in each zip explains how to set up OSC in TotalMix FX.
