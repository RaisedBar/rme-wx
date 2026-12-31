# TotalMix Access

An accessible remote control for RME **TotalMix FX**, using its OSC interface. Written in C++20 with
wxWidgets. Accessibility with screen readers (NVDA, JAWS, Narrator) comes first. Where that allows, the
layout follows the TotalMix FX window.

The protocol comes from RME's OSC table, `OscTableTotalMix_240722` (TotalMix FX 1.96, 22.07.2024).
The page-select message (`/1` to `/4` with no arguments) comes from RME's TouchOSC template
`TestTMOsc5_8.tosc`.

The structure follows the 3rd Wave / Prophet '08 editors (`..\3wx`, `..\p8wx`): a core / app split, the
same accessibility layer (`Accessibility.h`, UIA announcements, `ChangeAnnouncer`), `settings.xml` and the
same audit script.

## Installing (Windows)

Windows 10 or 11, 64-bit. There is no installer: unzip `TotalMixAccess-<version>-windows-x64.zip` and run
`TotalMixAccess.exe`. The program is that one file, so you can keep it in any folder, or on a USB stick. To
update it, close it and replace the file. To remove it, delete the file, and `%APPDATA%\TotalMixAccess` if you
don't want to keep your settings.

NVDA needs nothing extra. For JAWS, see Accessibility below: volumes and pan need nothing extra, and the zip has
files that make JAWS read the other sliders properly.

## Building (Windows, Visual Studio 2022)

wxWidgets comes from vcpkg in classic mode, installed into this project's own folder,
`vcpkg_installed\` (not committed; `Directory.Build.props` points the build there). It needs the
MSBuild integration (`vcpkg integrate install`, already done on this machine). From the project
folder, in a Command Prompt, run:

```
vcpkg install "wxwidgets[webview]:x64-windows-static" --x-install-root=%CD%\vcpkg_installed
vcpkg integrate install
```

The `webview` feature is for F1 help, which shows its page in a web view (Microsoft Edge WebView2) so
screen readers can use browse mode. Without
the WebView2 runtime, help appears in a read-only text box instead.

Don't install wxWidgets into vcpkg's shared `installed\` folder. The MSBuild integration applies to
every project on the computer and links all of the libraries there, so projects that build their own
wxWidgets would get vcpkg's copy as well.

The libraries and the Visual C++ runtime are linked into the program, so `TotalMixAccess.exe` is one file that
needs nothing beside it.

Then open `TotalMixAccess.sln`, pick `Debug|x64` or `Release|x64` and build. From the command line:

```
msbuild TotalMixAccess.sln /p:Configuration=Release /p:Platform=x64 /m
bin\x64\Release\TotalMixTests.exe
```

Output goes to `bin\x64\<Configuration>\`. `TotalMixAccess.exe` can be copied anywhere on its own.

CMake also works (`cmake --preset windows-vs2022`, or `macos-xcode` on a Mac). Set `VCPKG_ROOT` first. The
presets turn vcpkg manifest mode off.

| Project | Contents |
|---|---|
| `src/core` (static lib, no GUI) | `Osc` (OSC 1.0 messages and bundles), `UdpSocket` (non-blocking UDP, polled), `Scale` (RME fader and frequency curves, value text), `Params` (the RME OSC table), `Link` (is TotalMix sending / answering?), `PortCheck` (which program holds a UDP port), `VoiceCommand` (voice command language and parser), `CommandSequencer` (runs a voice command across TotalMix's pages), `Mackie` (the Mackie Control protocol and what the surface's controls do) |
| `src/app` | Main frame, `MixerPanel` (page 1), `PagePanel` (pages 2 to 4, and the Control Room and Global tabs, built from the table), `BusSelector`, `ParamControls`, settings, accessibility layer |
| `tests` | Core tests: OSC encoding, bundles, malformed packets, scales, table, UDP loopback |
| `tools` | `a11y-audit.ps1`: checks that every control in the running app has an MSAA and UIA name. `surface-test.py`: end-to-end test of the control surface with a fake TotalMix FX and a fake surface. `fake-totalmix.py`: a fake TotalMix FX (OSC page 1: rows, banks, submixes, mute, solo and the Control Room buttons) for trying the app and its surfaces without an RME interface; `--layout` prints the settings.xml layout to use with it. `midi-monitor.py`: prints what a MIDI device sends, one plain line per message |

## Setting up TotalMix FX

1. In TotalMix FX choose **Options > Enable OSC Control**.
2. Open **Options > Settings > OSC**. Tick **In Use** for one Remote Controller and set:
   - **Remote Controller Address**: the IP address of the computer running TotalMix Access
     (`127.0.0.1` on the same computer).
   - **Port incoming**: 7001. TotalMix Access sends to this port.
   - **Port outgoing**: 9001. TotalMix Access listens on this port.
   - **Number of faders per bank**: 8, or match it in TotalMix Access. TotalMix Access shows at most 8.
3. In TotalMix Access, open **TotalMix > OSC Settings** (Ctrl+M) if anything differs. The dialog opens
   by itself the first time.

Settings are saved in `%APPDATA%\TotalMixAccess\settings.xml`. The file also holds the announcement
delay (`debounceSeconds`).

## How it works

TotalMix FX's OSC is page based, in the style of a Mackie controller. TotalMix sends data for only
one page at a time, so each page is a tab here. Alt+1 to Alt+6 go to the tabs:

1. **Mixer** (OSC page `/1/`): the row (Inputs / Playbacks / Outputs), navigation and a bank of
   channel strips.
2. **Channel Settings** (`/2/`): one channel's fader, settings (gain, 48V, phase, width, FX send,
   ...), low cut, EQ, dynamics and auto level.
3. **FX and Snapshots** (`/3/`): reverb, echo, snapshots 1 to 8, mute / solo / fader groups, the
   recorder (DURec), undo / redo.
4. **Room EQ** (`/4/`): one output's delay, volume correction and 9 bands. TotalMix switches to the
   Outputs row.
5. **Control Room** (part of `/1/`): main out volume, dim, recall, mono, speaker B, speaker B
   linked, mute FX, external in and talkback.
6. **Global** (part of `/1/`): global mute, global solo and trim gains.

Changing tabs sends `/1` to `/4`; the Control Room and Global tabs send `/1`. TotalMix FX then
re-sends the whole page. F5 refreshes the current page.

On every tab, Tab and Shift+Tab stay within the page: Tab from the last control goes back to the
first. Ctrl+Tab and Ctrl+Shift+Tab (or Ctrl+Page Down and Ctrl+Page Up) change the tab.

Alt+2 on a Mixer strip opens that channel in Channel Settings, with the focus on its Volume; the
strip's Settings button does the same. Alt+1 goes back to the control you were on in the Mixer.
Otherwise the Mixer tab starts on the first channel's Volume.

The screen reader hears the tab's name first when the tab changes, then the channel and the
control: "Mixer, AN 1, Volume slider" or "Channel Settings, AN 1, Volume slider". JAWS says the
label of a group box before the control in it, so on the Mixer the tab's name goes into the strip's
label ("Mixer, AN 1") until the focus leaves the strip.

TotalMix Access keeps speaking while another program is in front, such as your DAW: changes from a
control surface or voice command, clipping and feedback warnings, test steps and finished checks.
Screen readers ignore announcements from a window in the background, so then it speaks through the
screen reader's own interface:

- NVDA: through NV Access's controller client, `nvdaControllerClient.dll`, which is inside the program
  (from `third_party/nvda-controller-client`; LGPL 2.1, see the licence there). While it is in use, a copy
  is in the temporary folder.
- JAWS: through JAWS's own API, which is installed with JAWS.
- VoiceOver on macOS: through AppleScript. Turn on "Allow VoiceOver to be controlled with AppleScript"
  in VoiceOver Utility, under General. The first time, macOS asks whether TotalMix Access may control
  VoiceOver; choose Allow. If you chose Don't Allow, change it in System Settings > Privacy & Security >
  Automation.
- Narrator and other screen readers hear nothing from it in the background.

Nothing is spoken in the background while Windows is locked or shows a secure screen. View > Speak in
the Background turns background speech off.

The Mixer tab looks like TotalMix FX. The row selector and bank navigation are at the top. The channel
strips run left to right. TotalMix FX's Control Room and Global sections have tabs of their own, so
Tab goes from the last strip's last control back to the row selector. Each strip shows, top to bottom:

- gain and 48V (Inputs row only)
- pan
- mute
- solo (Inputs and Playbacks rows)
- cue (Outputs row)
- select
- a vertical fader
- the level
- a **Settings** button, TotalMix's wrench

Controls that TotalMix FX does not support on the current row are hidden. On the Inputs and Playbacks
rows the faders are the sends to the submix chosen in the **Submix** list. Its entries give the number
and the name of each submix ("2: Phones 1/2"). TotalMix FX sends only the name of the submix shown, so
the app learns the names when it connects:

1. It pages through each row (Inputs, Playbacks, Outputs) with TotalMix's own Previous and Next bank
   buttons, which stop at the ends. That gives every row's strips and its last strip. A `/setSubmix`
   value past the last output crashes TotalMix FX (seen with a UFX+), so the app never sends one, and it
   never sends a channel number past the end of a row either.
2. It puts back the row and the bank, using the bank and Next channel buttons, until the bank starts
   with the same strip as before.
3. It selects each submix in turn up to the last output, then selects the original one again.

This takes a minute or more. The app says when it starts and when it has finished, and refuses
changes in between, because they would land on whatever channel the scan is showing. Until then, the
list holds only the submix shown, and **Bank start** is unavailable.

What it learns is saved in `settings.xml`, so the next start does not scan. It checks the saved names
instead, in about half a second: the submix shown, and every channel of the bank shown, must be among
them, and no submix number may be past the outputs. If they are not, the app says so and scans again.
Rename Channel in this app updates the saved names. **Mixer > Learn Submix Names** scans again, e.g.
after renaming outputs or changing channels in TotalMix FX that the check would not notice. TotalMix
FX shortens submix names to 11 characters. A submix chosen in TotalMix FX itself is spoken ("Submix
Phones 1/2").

**Bank start** goes up to the highest channel number known to exist on the row: the number of strips
at first (a stereo strip uses two numbers, so there are at least that many), or the exact last channel
once Voice > Learn Channel Names has run.

## Accessibility

- Only native controls are used: check boxes, buttons, toggle buttons, sliders, spin controls, read-only
  edits, radio buttons and a notebook. Every interactive control has an explicit accessible name (MSAA
  and UI Automation). `tools\a11y-audit.ps1` checks this; the last run found 248 controls, all named.
- Every strip has the same controls, so their names start with the channel name: "AN 1 Volume",
  "AN 1 Mute". Each strip is also a group named after the channel. On pages 2 to 4 the group boxes give
  the context, and names are just the parameter ("Band 1 gain").
- Ctrl+Delete sets a volume to 0 dB and a pan to the centre, as a double click does in TotalMix FX. It does
  nothing on Main out, where 0 dB could be very loud, or on settings whose default RME does not document.
- On Windows, volumes and pan are lists of values, which JAWS reads without any settings files. Volumes have the
  loudest first, so Up is louder; pan has the left first, so Left Arrow moves left. Page Up and Page Down move 3 dB, Home is +6 dB and End is off. Typing does not
  choose a level. A level between the 0.5 dB steps, set in TotalMix FX, is shown as it is.
- A slider's accessible value is text, not a position: "-5.5 dB", "L20", "Bell", "1.25 kHz".
  - **JAWS needs a settings file to read this text.** JAWS reads Windows sliders itself and speaks
    their position as a percentage, ignoring the text the app gives. `TotalMixAccess.jcf` (next to the program
    in the Windows zip, and in the `jaws` folder of the source) tells JAWS to use the app's
    text for sliders in TotalMix Access only. Copy it to your JAWS user settings folder, for example
    `%APPDATA%\Freedom Scientific\JAWS\2027\Settings\enu`, using your JAWS version and language. If
    a `TotalMixAccess.jcf` is already there, add its two lines to that file instead. Then switch away
    from TotalMix Access and back. Tested with JAWS 2027 on Windows 11.
  - **JAWS also needs a keyboard file for the bank keys.** In JAWS, Ctrl+Left and Ctrl+Right read
    the previous or next word, so JAWS speaks the slider's value before the app announces the new
    bank. `TotalMixAccess.jkm`, next to `TotalMixAccess.jcf`, makes JAWS pass those two keys straight
    to TotalMix Access, in this app only. Copy it to the same folder. If a `TotalMixAccess.jkm` is
    already there, add its lines under `[Common Keys]` in that file instead.
  - **And a script for the faders.** On Up / Down Arrow, JAWS speaks a slider from what it saw
    last, so it said the value from before the key press. The app moves its sliders silently on
    those keys and announces the new value itself. `TotalMixAccess.jsb` (compiled from
    `TotalMixAccess.jss` with JAWS 2027) stops JAWS speaking the old value. It also makes each new
    announcement from the app cut off the one before, instead of waiting for it, and makes JAWSKey+Q
    say that the TotalMix Access scripts are loaded. Copy both to the same folder. If you already
    have scripts for TotalMix Access, add the functions in
    `TotalMixAccess.jss` to yours and compile them with the JAWS Script Manager.
  - Faders move in 0.5 dB steps with Up / Down and 3 dB with Page Up / Page Down. Up is louder.
  - Fader, pan, frequency and type values are computed locally with RME's formulas. They are then
    replaced by TotalMix's own display string (the `...Val` messages).
  - For values whose scale only TotalMix knows (compressor ratio, attack, Q, gain, ...), the slider first
    reads a percentage. TotalMix's value, e.g. "2.5 ms", is spoken when it arrives.
- Changes made in TotalMix FX, or by another controller, are spoken after a short delay, e.g.
  "AN 3 Mute on". Bursts of more than four changes are summarised.
  - Echoes of your own changes are not spoken, and neither are page refreshes after a page change, bank
    change or snapshot load.
  - After navigating, the new bank is spoken ("Channels AN 1 to AN 8"), and so are the channel name on
    Channel Settings / Room EQ, row changes, the submix name and the recorder state.
  - If TotalMix FX refuses a change, e.g. 48V on a channel without phantom power, the real state is
    spoken.
- On the Mixer tab, Alt+Up / Alt+Down move to the previous / next row (Inputs, Playbacks, Outputs),
  and the new row is spoken. Ctrl+Shift+I / P / O jump to a row directly.
- Ctrl+1 to Ctrl+8 move to the first control (normally the fader) of strip 1 to 8 in the bank shown,
  from any tab. Ctrl+Left and Ctrl+Right go to the previous and next bank. Ctrl+Shift+S moves to
  the Submix list.
- Ctrl+Shift+L speaks the level of the strip with the focus, or of the channel on Channel Settings.
  Levels are never announced on their own.
- Mixer > Check for Noise finds channels that make noise (hum, hiss, buzz) while nothing is playing.
  Stop playback first. Choose the level to report above (default -80 dB) and how long to listen to
  each bank (default 2 seconds). TotalMix Access shows every bank of the Inputs, Playbacks and Outputs
  rows in turn, using only TotalMix's row and bank buttons, and keeps the highest level meter reading of
  each channel. It then puts the row, bank and page back, speaks a summary and opens a report: the
  channels above the level, loudest first, then any channel without level data, then every channel
  checked. The report is plain text and can be copied. Changing the page cancels the check.
  Some interfaces, such as the Fireface UFX+, send level meters only as meter positions with no dB
  values. Then any channel whose meter moves at all counts as noisy, and the report and Speak Levels
  (Ctrl+Shift+L) give its level as a percentage of the meter.
- Mixer > Check for Clipping finds channels whose level meter reaches the top (full scale) and says
  where the level comes from. Play the music that clips, ideally a loop or a held chord, and keep
  playing until the report opens. Choose how long to listen to each bank (default 5 seconds).
  TotalMix Access shows every bank of the Inputs, Playbacks and Outputs rows in turn, as the noise
  check does, and counts how often each meter reaches the top. Then, for each output that clipped, it
  selects that output's submix (using only submix numbers it has learned) and reads the Inputs and
  Playbacks faders, to list the channels that feed it. It changes nothing in the mix, puts the submix,
  row, bank and page back, speaks a summary and opens a report:
  - each channel that clipped, most often first. An input clipped before TotalMix FX: lower what is
    plugged in, or the input's gain or reference level. A playback came clipped from the computer. An
    output's submix adds up to too much: the report lists the channels turned up in it that were
    playing, with their faders and meter peaks, and says which are above 0 dB;
  - effects in Feedback Pairs whose return peaked clearly higher than their send, which may be
    distorting;
  - every channel that played, loudest first, then the silent ones.
  Meter readings are a percentage of the meter's height. TotalMix FX sends no dB value for its meters,
  so none is given.
- Mixer > Warn About Clipping (on by default) says "Clipping on Output 3rd Wave" when a meter of the
  bank shown, or of the channel on Channel Settings, reaches the top: once per channel every 10
  seconds, and never while a check or voice command is running.
- Mixer > Find Distortion finds which external effect distorts, when the distortion is made inside an
  effect and no meter reaches the top. Choose the effect returns to test (from Feedback Pairs) and
  how long each step lasts (default 15 seconds), then play continuously, the same way throughout.
  In the submix TotalMix FX shows, the test has everything on, then every return down, then each
  return down on its own, then everything on again. Each step is announced by its number only
  ("Step 3"), so you judge by ear. Afterwards, tick the steps where the distortion stopped; the result
  says what each step was and which effect it points to, or that it comes from the dry sound. Every
  fader is read before anything changes and put back at the end. Switching to another page stops the
  test, and the faders are still put back.
- Feedback warnings for external effects. An effect is fed from a submix (its send) and comes back on
  an input (its return). If the return's fader is up in its own submix, or effects feed each other
  round a chain (Cosmic into Sea Legs and Sea Legs into Cosmic), the sound feeds back.
  - Mixer > Feedback Pairs lists the effects: each send submix and its return on the Inputs row. The
    first time, it suggests every submix that has an input of the same name ("Sea Legs" and "Sea
    Legs"); remove any that are not effects, add any with different names, and press OK. TotalMix
    Access also mentions the suggestions once after learning the submix names. Renaming a channel in
    the app keeps the pairs up to date.
  - While you mix, whenever the Mixer tab shows the Inputs row, TotalMix Access notes each fader's
    level in the submix shown, waits until the values settle, and warns about each new loop once, for
    example "Warning. Feedback loop: the Sea Legs return is at +6.0 dB in its own send, the Sea Legs
    submix." Loops through two or more effects are found from the levels it has seen in each submix.
  - Mixer > Check for Feedback selects each send submix in turn and reads every bank of the Inputs
    row, using only submix numbers it has learned and TotalMix's bank buttons. It changes nothing in
    the mix, puts the submix, row, bank and page back, speaks a summary and opens a report: the loops,
    the pairs checked, and every return sent to an effect submix.
  - It only warns. Pull the fader down yourself.
- Mixer > Copy Submix copies the mix of one output to another, such as from the speakers to the headphones: the
  volume and pan of every input and playback. Mute and solo are the same in every submix, and the output's own
  volume is left alone. Both mixes are read first and the result is checked at the end. Changing the tab stops
  the copy and puts the old mix back. **Mixer > Undo Copy Submix** puts it back later, until the app is closed or
  another submix is copied. The copy is refused while Trim gains is on, because one fader would then move others.
- Mixer > Mirror Submix makes one output follow another output's mix, such as the headphones following the speakers,
  until **Mixer > Remove Mirror** ends it. Each output keeps its own volume. TotalMix FX has no remote command for
  this, so it works like Rename Channel: first save your current setup to a Quick Workspace in TotalMix FX; TotalMix
  Access then puts the mirror into that file, and TotalMix FX loads it. Anything changed after saving is lost. The
  file as it was is kept next to it, with `.bak` added to its name. After Remove Mirror the output keeps the mix it
  had as a mirror. Windows only.
- Mixer > Rename Channel (F2) renames the channel of the strip with the focus, or the channel on
  Channel Settings. TotalMix FX ignores names sent over OSC, so the rename goes through a Quick
  Workspace. First save your current setup to a Quick Workspace in TotalMix FX. TotalMix Access then
  writes the new name (at most 11 characters; empty gives back the default name) into that workspace
  file (`%LOCALAPPDATA%\TotalMixFX\preset<n>.tmws`, Windows only), keeps the old file as
  `preset<n>.tmws.bak`, and sends `/loadQuickWorkspace` so that TotalMix FX loads it. It finds the
  channel by its number, so Voice > Learn Channel Names must have run in this session. It refuses if the
  workspace's names for learned channels differ from what TotalMix FX shows, because loading an older
  workspace would bring back an older mix. Loading a workspace moves TotalMix FX to the Inputs row, so
  TotalMix Access then puts back the row, bank, Channel Settings channel and focus, and checks that the
  new name appears.
- Connection problems and results go to the status bar and the OSC log, and are also spoken. These
  include: port in use, no reply from TotalMix FX (with the cause and what to do; see below), receiving
  data, and data stopping.
- Ctrl+K checks the connection. Every function is reachable from the keyboard; Shift+F1 lists the
  shortcuts.
- F1 gives help on the control with the focus: what it does in TotalMix FX, its current value, how to
  change it from the keyboard and its OSC address, then the group and the tab it is on. The help is a
  web page, so a screen reader's browse mode, headings and lists work in it. Escape closes it, and
  Shift+F1 moves on to the shortcut list. Without the WebView2 runtime it is a read-only text box.

### When TotalMix FX does not answer

A connection check passes only when TotalMix FX reacts to our request. Level meters don't count,
because TotalMix sends them whether or not it receives anything. If TotalMix FX runs on this computer
and the check fails, the app looks at the UDP ports to say why. It reports:

- **Another program holds the Send port.** For example: "UDP port 7001 on this computer is in use by
  sntlkeyssrvr.exe, not by TotalMix FX". The Sentinel Keys Server licence service uses 7001, which is
  TotalMix's default.
- **The port TotalMix FX really listens on**, if it differs from the Send port ("TotalMix FX is listening
  on port 7002: set the Send port to 7002"). If TotalMix isn't listening anywhere, a free port is
  suggested instead.
- **Nothing is listening on the Send port.**
- **TotalMix FX listens on the Send port but doesn't answer.** First switch to TotalMix FX and check
  that it is showing its mixer. When it connects to the interface, it can ask whether to use the
  settings stored in the device or those in TotalMix FX. Its window is then titled "Connect to" and
  the interface's name, and it doesn't answer OSC until you choose. If the mixer is showing, check
  TotalMix FX's Remote Controller Address and Port outgoing.
- **The Send and Receive ports are the same.**
- **TotalMix FX is sending level meters but ignoring our requests.**

## Voice control (Windows)

**Voice > Voice Control** (Ctrl+Shift+V) listens for spoken commands. Every command starts with a wake
word, "TotalMix" by default, spoken as "total mix". A different wake word can be set in Voice Settings:

| Say | Does |
|---|---|
| TotalMix snapshot 3 | loads snapshot 3 (1 to 8) |
| TotalMix input 5 volume minus 10 | sets the fader to -10 dB (also: volume plus 3, volume zero, volume off) |
| TotalMix input 5 volume up 3 | raises it by 3 dB (up / down, at most 12 dB; raising stops at 0 dB) |
| TotalMix playback 2 pan left 30 | pan / balance (left / right 0 to 100, pan center) |
| TotalMix input 5 mute | mute / unmute (only toggles when needed) |
| TotalMix input 2 effects send minus 12 | FX (reverb / echo) send (also: effects send off; inputs and playbacks) |
| TotalMix reverb off | reverb / echo on or off |
| TotalMix undo / TotalMix redo | TotalMix undo / redo |
| TotalMix stop listening | turns voice control off |

Help > Voice Commands lists the commands.

- **Channels** are a row and a number ("input 5", "playback 2", "output 3"), or a channel name ("vocal").
  The number is TotalMix's channel number, counting every mono channel: a stereo pair is reached by its
  left number, and the right number is refused with a spoken explanation. Names of the bank shown on
  the Mixer tab always work. **Voice > Learn Channel Names** steps through every channel of every row,
  so all names work. It stops at each row's last strip, then puts back the row and bank. Names are
  also learned whenever a channel is reached by number.
- **Channel numbers past the end** are refused before anything is sent, because they can crash
  TotalMix FX. Until Learn Channel Names has run, the limit is the row's strip count ("Input 40 is past
  the inputs known so far, up to number 30"); after it, the real last channel ("Input 99 does not
  exist. The last input is number 60").
- **Microphone:** only a headset. That is a capture device whose Windows form factor is Headset, or whose
  name says headset or hands-free. The default microphone, webcams and the audio interface inputs are
  never used, because they hear the monitors and the screen reader. When the headset is unplugged,
  voice control pauses and says so. It resumes when a headset is connected. Voice > Voice Settings can
  name a specific microphone instead.
- **How it runs:** TotalMix FX's OSC works one page at a time. A channel command therefore:
  1. selects the row;
  2. selects the channel (`/setBankStart`, or `/setOffsetInBank` for a name in the bank shown);
  3. switches TotalMix to page 2 and checks the channel name it sends back;
  4. sets the value;
  5. returns TotalMix to the page you were on.

  Snapshots, reverb / echo and undo / redo use page 3 the same way. The page traffic in between is not
  spoken. A command by number moves the mixer bank to start at that channel.
- **Spoken feedback:** the screen reader says the command as soon as it is heard ("Input 5 pan
  center"), then the result when it is done ("Taurus 3 pan center", or why it failed). A phrase that
  starts with the wake word but is not a command gets "Command not recognised". The wake word on its
  own gets "Say a command after TotalMix, for example TotalMix snapshot 2". A command heard below
  the minimum confidence is not run and gets "Command not recognised, please repeat".
- **FX send:** RME's table gives no curve for the FX send. The app tries values until TotalMix's own
  display string matches the requested dB, within 0.25 dB.
- **Recognition** uses the Windows SAPI 5 recogniser with a fixed command grammar, offline. It needs
  Windows' English speech recognition (US, UK and other English variants work). Anything else said
  after the wake word is caught and not run, rather than forced onto the closest command. Results below
  the **minimum confidence** (Voice Settings, default 50%) are not run. Every phrase heard is written to
  the OSC log with its confidence.
- **Testing without a microphone:** set `TOTALMIX_VOICE_TEST_WAV` to a WAV file before starting the app.
  It then recognises that file instead of a microphone and only logs what it would do. Also set
  `TOTALMIX_VOICE_TEST_RUN=1` to really send the commands.
- macOS: not available yet.

## Control surface (Windows)

A Mackie Control surface (a Mackie Control Universal, a Behringer X-Touch, or another surface in Mackie
Control mode) can drive the mixer, with speech telling you where you are.

The surface connects to TotalMix Access, not to TotalMix FX. TotalMix FX keeps its own position for
its Mackie Control remote and never says where it is, so the app could not tell which channel a fader
belongs to. Here the surface's faders are the strips of the Mixer tab's bank, and TotalMix Access sends
every move to TotalMix FX over OSC.

To set it up:

1. In TotalMix FX, open **Options > Settings > MIDI** and untick **In Use** for any remote that uses the
   surface's ports. A MIDI port can only be open in one program at a time.
2. Put the surface in Mackie Control mode.
3. In TotalMix Access, open **TotalMix > Control Surfaces** (Ctrl+Shift+M) and press **Add**. Give the
   surface a name (for example Desk), and choose its type and its MIDI input and output. The output
   moves the motor faders, lights the buttons and shows the channel names on the display. The surface
   still works without one.

You can add as many surfaces as you like, for example one at the desk and one in the live room. They
all control the Mixer tab's bank, row and submix, so moving them from one surface moves them for all,
and each surface's motor faders and lights follow changes made on the others. A change is said once,
by the app, whichever surface made it. In the list, Enter edits the selected surface and Delete removes
it; **Use this surface** in its settings turns it off without removing it. Changes take effect when you
press OK, and surfaces whose settings did not change stay connected.

The surfaces are saved in settings.xml under `<Surfaces>`. A settings file from an earlier version, with
one `<Surface>`, is read as one surface called Surface 1.

If a port is missing or in use, the app says so once, with the surface's name, and tries again every 5
seconds, so a surface that is switched on later is found. Help > Control Surfaces lists every button.

Hearing where you are:

- Touch a fader: its channel and level ("AN 3, -6.0 dB"). The master fader says "Main out".
- Name/Value: the submix, the row and the channels of the bank ("Submix Phones 1/2, Inputs row, channels
  AN 1 to AN 8").
- Changes of submix, row and bank are spoken, and so is each change you make once TotalMix FX has
  taken it ("AN 3 Volume -10.0 dB", "PB 2 Mute on"). This includes changes made just after a bank or
  row change, when the app does not announce TotalMix FX's own page refresh.
- A button that does nothing says its name ("Save, not used").
- Help mode: press Shift twice quickly. Every control then says what it does, and the channel and value
  it would change ("Mute 2: mute AN 2", "Fader 1: volume of AN 1, now -6.0 dB"), and changes nothing.
  Press Shift twice again to leave it.

What the controls do (after RME's own Mackie Control mapping, where it has one):

- Faders 1 to 8: volume. On the Inputs and Playbacks rows, how much goes to the submix. Master fader:
  Main Out volume.
- V-Pots: pan. Press a V-Pot to centre it.
- Mute and Select: mute and select. Solo: solo, or cue on the Outputs row.
- Jog wheel: previous or next submix, on any row.
- Rec 1 to 8 on the Outputs row: make that output the submix, as RME's mapping does.
- Cursor Up and Down: previous or next row. Inputs, Audio Tracks and Outputs (global view): that row.
  Their lights show the row.
- Cursor Left and Right, Bank Left and Right: previous or next bank. Channel Left and Right, Rewind and
  Fast Forward: move the bank by one channel.
- F1 to F8: snapshots 1 to 8. Undo: TotalMix FX undo.
- EQ: global mute. Plug-in: global solo. Stop: dim. Play: talkback. Pan: mono. Flip: speaker B.

Using the surface while Channel Settings, FX and Snapshots or Room EQ is shown goes to the Mixer tab
first: TotalMix FX shows one OSC page at a time, and the surface works on the mixer page. While the app
is busy in TotalMix FX (learning submix names, a voice command, a noise or feedback check), the surface
changes nothing and says why at most every 3 seconds.

Fader moves are sent at most once every 20 ms. A motor fader is not moved while it is touched, or for
0.4 seconds after it was last moved or let go, so it does not fight your hand on surfaces without
touch sensing.

Testing: `tools\surface-test.py` runs the app against a fake TotalMix FX and a fake surface on loopMIDI
ports, and checks what it sends and says. It sets `TOTALMIX_SPEECH_LOG`, which makes the app append
every announcement to that file. The core tests cover the protocol and the mapping. vSurface (a separate project),
a virtual Mackie Control with accessible controls, can stand in for the hardware on loopMIDI ports.

Not tested yet with a real Mackie Control Universal or X-Touch, or with TotalMix FX itself.

### Arturia BeatStep Pro

Choose Arturia BeatStep Pro as the surface type in TotalMix > Control Surfaces (Add or Edit), then choose its two
ports; the choices are saved. The MIDI input is the port its knobs and step buttons send Mackie Control
on, and the Pads MIDI input the port its pads send on. The BeatStep Pro sends Mackie Control only over USB,
never from its MIDI out socket, so connect it by USB: to the computer, where its ports are MIDIIN2
(Arturia BeatStep Pro) and Arturia BeatStep Pro, or to a MIDI interface with a USB host port, which may
name them differently. If both kinds of message arrive on one port, choose it for both; then only notes
and control changes on channel 1 count, so sequencers playing on other channels change nothing. The
ports are never chosen automatically, because a MIDI interface can name them anything and there may be
more than one BeatStep Pro. Nothing is sent to the BeatStep Pro, because notes sent to it could play its
sequencers.

Use it in Control Mode with KNOBS pressed. In the sequencer modes it sends nothing that the app uses, so
the sequencers work as normal. Its transport buttons are never used: they start and stop the sequencers.

- Bottom knobs 1 to 8: volume. The knobs report a position of their own and ignore what is sent to them,
  so the app uses the change between readings and the volume never jumps. Each click is 1/128 of the
  fader's travel, more when turned fast. The first turn of a knob only says its channel and level.
- Top knobs: pan. The first turn of a knob only says its channel and pan ("AN 1, pan Center").
- Step buttons: odd ones solo (cue on the Outputs row), even ones mute. Steps 1 and 2 are channel 1,
  steps 3 and 4 channel 2, and so on.
- Bottom row of pads, from the left; with pad 8 held, the job in brackets:
  - Pads 1 and 2: previous and next bank (previous and next row).
  - Pads 3 and 4: previous and next submix (say the submix; say the row and the channels).
  - Pad 5: dim (talkback). Pad 6: mono (speaker B). Pad 7: global mute (global solo).
  - Pad 8 tapped: the submix, the row and the channels. Tapped twice quickly: help mode on or off.
- Top row of pads, from the left (once set up as below); with pad 8 held, load snapshot 1 to 8:
  - Pads 9, 10 and 11: Inputs, Playbacks and Outputs row.
  - Pads 12 and 13: move the bank back or on by one channel.
  - Pad 14: TotalMix FX undo.
  - Pads 15 and 16: Main out volume down or up by 1 dB.
- The BeatStep Pro's own Shift, arrows and touch strip send nothing, and KNOBS sends nothing when
  pressed. So when a knob is turned in Control Mode without KNOBS (it then sends a control change of 64
  and then 63 or 65, which Mackie Control never sends), the app says "the knobs are not in Mackie mode.
  In Control Mode, press KNOBS", with the surface's name, at most every 5 seconds. The next knob turn
  in Mackie mode starts with "Mackie mode on". Leaving Control Mode for a sequencer can't be noticed,
  but the sequencers change nothing in TotalMix FX. This needs the Pads MIDI input.

#### Setting up the top row of pads

Out of the box the top row sends control changes 48 to 55, and three of them are the same as the
transport buttons (Record 50, Stop 51, Play 54), so the app ignores them. To use them, give them other
numbers in Arturia's MIDI Control Center, in the Control Mode preset:

- Pads 9 to 16 (top row, from the left): Mode CC, CC numbers 102 to 109 (pad 9 is 102, pad 16 is
  109), MIDI channel 1, Min 0, Max 127, Play mode Gate.
- Leave pads 1 to 8 (bottom row) at CC 40 to 47, and check that they too are on MIDI channel 1 with Play
  mode Gate. Gate matters: the app needs the release of pad 8 to tell a tap from a hold.
- Channel 1, not User: the User channel can be changed from the front panel, and the app listens on
  channel 1 only.
- MIDI ports: USB (or USB and MIDI). The app gets the pads over USB, like the Mackie Control messages.

102 to 109 are undefined in the MIDI standard and clash with nothing the BeatStep Pro or Mackie Control
sends. Avoid 16 to 23 and 60 if the pads share a port with the Mackie Control messages: those are V-Pots
and the jog wheel.

`tools\midi-monitor.py` prints every MIDI message from a device, one plain line each, and was used to
find all of this.

## Limitations / testing status

- Tested with a Fireface UFX+ only as far as the connection goes. These parts were tested:
  - the core, with unit tests;
  - the app, which was started, audited, and fed a simulated TotalMix bundle on port 9001. Strip names,
    the Val display string, pan text, row and submix all updated;
  - the connection diagnosis, against a real port conflict with the Sentinel Keys Server;
  - page selection: sending `/2` then `/1` (no arguments) made TotalMix FX re-send page 1.

  The mixer controls have not yet been used with the real device.
- Voice control was tested with Windows text-to-speech WAV files in two voices (UK and US English), not
  yet with a person speaking into the headset:
  - every command form was recognised at 96 to 99% confidence;
  - the old wake word "Mixer" no longer triggers anything, but "Total, snapshot four" (with "mix" left
    off) was accepted at 91%;
  - an unknown channel name and ordinary chatter were rejected;
  - "input 5 pan center" ran end to end against TotalMix FX;
  - a channel number that is the right half of a stereo pair was refused.

  Against the real TotalMix FX, `/setBankStart` and `/setOffsetInBank` sent as floats work.
- TotalMix FX also sends `/1/labelS1` to `labelS8`. These are not in RME's table, and the app ignores
  them.
- Uncertain points to check with TotalMix FX:
  - Value types: everything is sent as float, as TouchOSC does, including `/setSubmix`, `/setBankStart`,
    `/setOffsetInBank` and `/loadQuickWorkspace`.
  - Selection lists are device dependent. The reverb type list (15 types) and echo types are not in
    RME's table. The EQ and low-cut type lists assume four entries. If a device has fewer, the slider
    positions will not match. TotalMix's own display string is always shown and spoken, so you still hear
    the real value.
  - The step count of linear sliders (100, 200 for pan and width) is a guess. TotalMix quantises the
    value itself.
  - "TotalMix FX stopped sending" is only detected while level meter data was arriving. Without it,
    TotalMix only sends changes.
- A bank has at most 8 strips. Set TotalMix's "Number of faders per bank" to 8 or fewer, and the same
  number here.
- Snapshot names and channel counts are not available through OSC.

## Licence

MIT, see `LICENSE`. RME and TotalMix are trademarks of RME Audio. This project is not affiliated with RME.
