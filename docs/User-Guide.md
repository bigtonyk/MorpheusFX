# MorphFX user guide

MorphFX is a delay that morphs. Each patch holds two complete settings - end A and end B - and
a single Morph Position control moves the sound between them: delay times, feedback, filters,
modulation and the Modern modules all travel together instead of switching in steps.

It installs as a VST3 and CLAP plug-in and also runs as a standalone application. It runs on
Windows 10 (x64) or newer and macOS 11 or newer. The Windows runtime is built in, so the setup
and the zip need no separate runtime package.

Step-by-step tutorials for each feature group are in
[tutorials/README.md](tutorials/README.md).

## Installing and opening

Download the installer for your system from the releases page at
<https://github.com/bigtonyk/MorpheusFX/releases>.

On Windows, run `MorphFX-<version>-windows-x64-setup.exe`. It installs for all users, so every
host on the machine finds its plug-in:

- **Plug-ins.** The setup places `MorphFX.vst3` in `C:\Program Files\Common Files\VST3`, the
  folder every VST3 host searches, and `MorphFX.clap` in `C:\Program Files\Common Files\CLAP`
  for CLAP hosts. Each host finds its plug-in after its next scan.
- **Standalone.** `MorphFX.exe` is installed under `Program Files\MorphFX`, with an entry in
  the Start menu and one on the desktop if you ask for it.
- **Guide, tutorials and licence.** `User-Guide.md`, the `Tutorials` folder of PDF lessons,
  the licence texts and the source offer sit beside the standalone.
- **Uninstall.** Windows Settings > Apps > Installed apps > MorphFX removes the plug-ins and
  the standalone.

The release also carries `MorphFX-<version>-windows-x64.zip` for a machine where the setup
cannot run: it holds the same files, and the plug-ins are a hand copy into your VST3 and CLAP
folders.

On a Mac, run `MorphFX-<version>-macos.pkg`. It places the VST3 plug-in in
`/Library/Audio/Plug-Ins/VST3`, the CLAP plug-in in `/Library/Audio/Plug-Ins/CLAP` and the
standalone in `Applications`; the zip is there for a hand copy as well. In a signed release
the plug-ins and app are signed and notarised, so the app opens without a warning. The package
file itself is not signed, so opening the package asks for Control-click > Open, or System
Settings > Privacy & Security > Open Anyway. An unsigned release asks for the same approval
for every Mac download.

- **Standalone.** Run `MorphFX.exe` (Windows) or `MorphFX.app` (Mac). It opens the saved
  audio device, or the system default on first run, and remembers the device and the last
  patch between
  launches; Ctrl+comma, or a right-click anywhere in the window, opens the device settings:
  the device type, then the input, the output, the sample rate and the buffer size, which are
  saved for the next launch as they are set. The MIDI inputs switched on in the same dialog
  are saved too, so a controller or a clock source is ready on the next launch. A right-click
  menu also carries **Record Output to WAV**: choose it to start writing the live output to a
  32-bit float WAV in `MorphFX Recordings` in your documents folder, and choose **Stop
  Recording** to close the file; the top strip names the file while it records and briefly
  shows the saved name when it stops. If the audio device stops, changes format or is
  unplugged during a recording, the recording stops and the top strip says why; a failed
  write to disk does the same.

The plug-in window is 620 x 768 pixels and not resizable, so it fits a 1366x768 laptop with the
taskbar showing. A host that asks for a bigger surface gets it at 125 or 150 percent: the window
then draws 775 x 960 or 930 x 1152 pixels, the same layout with bigger words and controls. A
request past 150 percent stops at 150, so the drawing never grows past the surface the layout
was measured for. If a host gives the plug-in less width, the preset strip closes its gaps and
narrows its buttons, so **Two files**, **Undo** and **A/B** stay inside the window.
The standalone is the same 620 x 768 with no title bar at all, so its whole
window is those pixels: drag it by the strip along its top edge (or with Alt held) and close
it with Ctrl+W, Alt+F4 or the cross beside the Effect switch. The strip also
carries the name, which is the one thing a title bar said that the window itself still has to.
On Windows it opens a named input over WASAPI rather
than DirectSound's `Primary Sound Capture Driver`, whose name stands for whatever the default
recording device happens to be. It writes what it opened to `MorphFX-standalone.log` in the
user's application data folder (`%APPDATA%\MorphFX\logs` on Windows, `~/Library/MorphFX/logs`
on macOS) - the device type, the input and output names and the channels that are live -
which answers an input that is not the microphone.

## The window at a glance

From the top down:

1. **Title row** - the **Effect** switch at the left, and at the right the output meter with
   its CLIP lamp, then Swap, B to A, A to B, Capture and Tap, with the LFO Division list
   beside Tap.
2. **Program row** - the program box, Import and Export, and the five page buttons
   (Classic, Matrix, Modern, Seq, Live).
3. **Preset strip** - the preset browser's two arrows and the name between them, with Undo
   and A/B at its right end.
4. **Morph row** - Position, Curve, Curve Type, Duration and Beats, with a column of six
   buttons at its right end: Morph to A and Morph to B, Freeze A and Freeze B under them,
   and Hear A and Hear B at the bottom.
5. **Morph lane** - the strip under the morph row showing where the pair sits between A and B,
   and the shape the curve gives the move.
6. **The working area** - either the two Classic panels (A end on the left, B end on the right),
   or the Matrix, Modern, Seq or Live page. One of the five is up at a time; the page buttons
   switch between them, and pressing the button for the page already up returns to Classic.

At the title row's right end sits the **output meter**: one bar per channel, the louder
channel's peak in dBFS, and a CLIP lamp. The lamp lights when a sample reaches full scale,
holds for two seconds, and clears early on a click. An empty meter while audio plays means the
plugin is passing nothing - see Troubleshooting.

Under the two bars the meter draws the **tail**: how long the echoes take to fall 60 dB, from
the delay and the feedback of the line that rings longest of the four. A longer delay or more
feedback draws a longer bar, and 10 s fills it. A cushion of feedback leaves a tail of a few
seconds; no feedback leaves one echo, which is one bar's worth of the delay. The bar is a
length, not a figure: point at the meter to read the seconds.

## Controls and gestures

The dials, lists and switches share one set of gestures.

- **Dials.** Drag up or down to turn one, or sideways; the wheel over it moves it too. The
  number under a dial is a box: click it, type the value, and press Enter to commit or Escape
  to leave it as it was. A unit, where the control has one, is in the name above the dial, so
  the box holds the number alone.
- **Lists.** Curve Type, Filter Type, Routing Mode, the envelope's destination, Step Division,
  Tempo Source, the Live page's knob targets, and the program and register boxes all open on a
  click and take one choice.
- **Switches.** A press latches it and the lit state is the state, so a host automating the
  same parameter moves the button. **Freeze** and **Mute** also hold: the switch is on for as
  long as the button is down, a press held for a quarter second lets go when you lift your
  finger, and a short press still latches. A screen reader hears the lit state: the switch
  reads as on while its lamp is lit. The **Effect** switch is a press on both ends' **Mute**
  switches at once rather than a third state of its own.
- **Matrix cells.** Each cell is a bar: drag it right for a positive weight and left for a
  negative one, and the number in the bar is the value.
- **Undo counts gestures, not values.** A whole drag of a dial or a cell, one choice in a
  value list and one switch in the module chooser are each one edit, so one press of **Undo**
  puts the pair back before the gesture began rather than one step of it.

## Morphing

| Control | Range | What it does |
| --- | --- | --- |
| Position | 0 to 1 | 0 is end A, 1 is end B, everything between is a blend. |
| Curve | 0 to 1 | How the blend is distributed from one end to the other. |
| Curve Type | Power, Smooth | Power skews towards one end; Smooth is slow-fast-slow. |
| Duration | 1 to 30000 ms | Travel time used by the two morph buttons. |
| Beats | 0 to 32 beats | 0 uses the milliseconds, otherwise this many quarter notes. |
| Preview | Off, A, B | Holds one end's sound while Position keeps its value. |

**Morph to A** and **Morph to B** glide Position to that end over Duration. Position written by
hand, by the host or by automation is adopted on the next block rather than glided: a move only
takes Duration when one of the two buttons starts it. A press of either button also releases
**Hear A** or **Hear B**, because a glide and a preview cannot both decide what sounds. Both
panels are live, so the usual shape is Position at 0 while editing end A, then Position at 1
while editing end B.

A **note** from the host's MIDI input makes the same move without the window: a note-on sends
the pair to the end it is not at, over Duration, and a second note brings it back, so a
footswitch can put the move on the beat. Its velocity does not matter, and a note that arrives
during a move turns the pair around from where it stands. The second press of **Hear A** and
the second note are the same idea for a hand and for a foot.

The **lane** under the morph row shows the axis the move runs along: A at its left end, B at its
right, the straight line a half curve gives, the bent line the curve in force gives over it, and
a marker where Position stands. It follows Position, Curve and Curve Type whichever way they
move - a knob, a glide, the sequencer or the host's own automation - so where the pair sits and
how the move is bent are one glance while the hands are busy. It is a display: a press on it
does nothing, and the controls above it are where a move is made.

**Beats** changes what Duration means. At 0 a glide takes the Duration in milliseconds; at any
other value it takes that many quarter notes of the tempo in force - the host's, a MIDI
clock's when **Tempo Source** is **Clock**, or the one **Tap** set - so four beats are four
seconds at 60 bpm and two at 120, and the same move sits in the bar wherever the tempo goes.

The **A to B** and **B to A** buttons at the title row's right end copy one end's whole setting
onto the other: its Classic values, its Modern values, its routing and its module set. A second
end can start from a finished sound rather than from Init. **Swap** exchanges the two ends in
one press. Position and Duration describe the pair rather than one end, so neither moves
them.

**Capture** writes the blend at the current Position into both ends: the pair goes on playing
what it played, and either end is now that sound, ready to be edited into the next patch. Both
ends take it because the engine weighs the two delay paths by Position, so one end on its own
would play only one path. Position does not move, so the sound stays where it was.

Both ends must build the same modules, because one set is written into both: if A and B differ,
the press is refused, a message names the two sets, and nothing changes - the pair goes on
playing what it played. Make the two sets match on the Modern page, then capture again.

**Hear A** and **Hear B**, under the morph buttons, hold that end's sound while Position keeps
its value: the pair is not disturbed, so an end can be shaped and heard on its own wherever
Position sits, and Position still reads where the blend is while you listen. Press the lit
button again to return to the pair. The preview is the host's **Preview** parameter too (Off, A
or B), so a host can automate it and a saved project carries it; a preset does not, because a
preset is the pair rather than what is being auditioned.

## Classic panel controls

Each end has the same controls. Editing A or B is audible even when Position sits at
the other end, because the engine republishes both sides as you edit.

| Control | Range | What it does |
| --- | --- | --- |
| Delay A | 0 to 2000 ms | Length of the A delay line. |
| Delay B | 0 to 2000 ms | Length of the B delay line. |
| Feedback A | -0.9 to 0.9 | How much A's output returns to A. Negative inverts. |
| Feedback B | -0.9 to 0.9 | The same for B. |
| Cross Feedback | -0.9 to 0.9 | How much each delay feeds the other. |
| LFO Rate | 0.01 to 20 Hz | Speed of the first modulator. |
| LFO Depth | 0 to 2000 ms | How far the first modulator moves the delay time. |
| LFO 2 Rate | 0.01 to 20 Hz | Speed of the second modulator. |
| LFO 2 Depth | 0 to 2000 ms | How far the second modulator moves the delay time. |
| Filter Cutoff | 20 to 20000 Hz | Corner of the filter on the wet signal. |
| Filter Resonance | 0.5 to 20 | Emphasis at the cutoff. |
| Mix | 0 to 1 | Dry to wet. |
| Mod FX | 0 to 1 | Level of path A's output. |
| Echo FX | 0 to 1 | Level of path B's output. |
| Diffusion | 0 to 1 | How wide that end's echo sounds; heard on the first repeat. |
| Loop Pitch | -12 to +12 semitones | How far each repeat moves in pitch; 0 is off. |
| Loop Colour | 0 to 1 | The age of that end's echo loop: Clean 0, Warm 1/3, Worn 2/3, Old 1. |
| Envelope | 0 to 1 | How strongly the envelope follower works. |
| Envelope Destination | one of ten | What the follower moves, listed below. |
| Envelope Amount | -1 to 1 | How far it moves that destination, and in which direction. |

The ten destinations for the follower are None, LFO Depth, LFO 2 Depth, Feedback A,
Feedback B, Cross Feedback, Filter Cutoff, Echo FX, Mod FX and Position. None leaves the
follower running but routed nowhere. Position is the pair's own axis: a source aimed there
moves the morph, so one row sweeps the sound from one end to the other, and the pair's
Position control keeps the value it holds.

Feedback values near 0.9 sustain longest; a negative value inverts the repeat it feeds back.

## MIDI program change

A program change message selects the row it names, so a keyboard can change the sound
without the window. It works on any MIDI channel. The number counts from 0, in the order
the program list shows: 0 is the first row. A number past the last row does nothing. The
new row arrives over the morph Duration, the same glide a row picked in the window takes.
The plugin tells the host which row it plays, so the host's own program display names the
same row.

## MIDI clock and transport

A MIDI clock sends 24 messages per quarter note. The **Tempo Source** list on the Sequencer
page chooses where the tempo in force comes from: **Host**, **Clock** or **Tap**. **Host** is
the default and follows the host's playhead; it ignores the clock's tempo. **Clock** follows
the clock's tempo and ignores the host's tempo. **Tap** follows the **Tap Tempo** value and
ignores both tempos. A steady clock moves the beat-based durations, every division, the LFO's
division and the sequencer with the beat. A tap holds until the next update from the chosen
source. No clock for one second holds the last tempo, so a stopped clock does not fall to
zero.

The clock also carries transport. **Start** sets the plugin's own position to 0 and plays.
**Continue** plays from the position where **Stop** paused it. **Stop** pauses the transport
and holds the sequencer on its step. Each clock moves the position by 1/24 beat while the
transport plays. The clock's transport drives the plugin, and the host's playhead with a
position still wins when it has one. This path does not depend on **Tempo Source**: choosing
**Host** or **Tap** ignores the clock's tempo, not its transport.

Only the standalone carries clock and Start, Continue and Stop to the plugin. Switch on the
MIDI input that carries the clock in the standalone's settings (Ctrl+comma, or a right-click),
and, for its tempo, choose **Clock** in **Tempo Source** on the Sequencer page. The VST3
plug-in does not
receive MIDI clock or these transport messages, because VST3 has no
event for system real-time messages. In a VST3 host the plugin uses the host's tempo and
transport, and many hosts do not send clock to a plug-in.

The standalone passes MIDI from every input switched on in its settings to the plugin: a
learned CC, a program change, a note, the clock and its Start, Continue and Stop messages. The
settings file keeps each switched-on input by name and identifier, and switches it on again
at the next launch.

## LFO Division

The **LFO Division** list beside **Tap** makes the first LFO follow the beat instead of a
speed in hertz. Pick a note value and one LFO cycle spans it at the tempo in force: 1/4 at
120 bpm is two cycles a second, and a tempo change moves the modulation with the echoes.
**Rate** is the first choice and hands the LFO back to its own rate control, so a patch that
never picks a division sounds as it did. The choice belongs to the session, not to the
patch: it is saved with the project and a preset does not carry it. The second LFO keeps its
own rate control.

## Keyboard

Every control can be reached and worked without a mouse. Tab steps forward through the
controls in the order they are drawn, Shift+Tab steps back, and a ring marks the control the
keys are on.

The window is readable as well as reachable. Each control has a name and a description for a
screen reader, so the reader says which end a control belongs to and what value it holds.
Every word is drawn at 4.5 to 1 or better against the surface behind it, which is the
contrast floor for normal text, so the dim line at the window's foot is still legible.

The window writes the few keys you need first on one line at its foot when it opens. That line
goes as soon as one of those keys works, so the rest of this section is the part to read.

| Key | What it does |
| --- | --- |
| Tab, Shift+Tab | Step to the next or the previous control |
| Up and Down arrow | Step the focused control by one step |
| Shift and an arrow | Ten steps at a time |
| Page Up, Page Down | A tenth of the control's range |
| Home, End | The lowest or the highest value |
| A digit or a letter | Type a value into the focused control |
| Return | Commit the typed value, or press the focused button |
| Escape | Abandon the typed value |
| Space | Press the focused button |
| Arrow on a list | Pick the next or the previous item; Return opens the list |
| Delete on the program box | End the row a saved document added |
| Alt+1, Alt+2, Alt+3, Alt+4, Alt+5 | Classic, Routing, Modern, Seq and Live |

A rename is a press and not a key: a second press on the program box opens the name over it,
Return commits and Escape cancels, as for a typed value. The keys do not take it, because a
function key belongs to the host.

The five pages also have their buttons, so the Alt keys are a shortcut and not the only way. On
a Mac the same keys are Option+1 to Option+5.
Everything else - Undo, Swap, B to A, A to B, Capture, the morph buttons and the copies - is a
button reached by Tab and has no key of its own. A key that carries Ctrl or Command, a
function key, or Alt with anything other than 1 to 5 is left to the host, so the window never
takes a key your host uses for its own Undo, its own save or its own menus.

In the standalone, Ctrl+, opens the audio settings, Ctrl+W closes the window, and the
right-click menu's **Record Output to WAV** writes the live output to a file.

## Troubleshooting

- **No sound in the standalone.** Watch the output meter first. Bars that move while nothing
  is heard put the silence after the plugin, in the device; an empty meter means the plugin is
  receiving nothing. Then open the audio settings (Ctrl+, or a right-click) and check the
  output device and sample rate: the window opens before the device does, so a failed open
  leaves the editor up and silent.
- **The plug-in is missing from the host.** Confirm the `MorphFX.vst3` folder is in a directory
  the host scans, and rescan.
- **A newer preset will not load fully.** Presets carry their version, and a build older than
  the file cannot know controls it did not have; open it in the build that wrote it.
- **Position will not stay where it is put.** The sequencer owns Position while it runs:
  switch **Sequencer On** off on the Seq page, and the pattern leaves Position on the step it
  reached.
- **A module switch will not stay on, or will not stay off.** The figure line under the
  switches says why: a set needs at least one module, cross feedback needs both delay lines,
  the LFO needs a delay, and the set has to fit the engine's budget at the format in force.
- **A preset is not in the strip.** The browser lists `MorpheusFX Presets` in your documents
  folder and nothing else; a file saved elsewhere opens with **Import**, and a file this
  build cannot read is left out rather than shown.
- **Tap did nothing.** Two presses make a tempo and the first only starts the count; a
  second press between 40 ms and 28 s after it is a tap, and anything else starts again.
- **The reverb or the pitch is silent.** Both are off at level 0, which is where a patch that
  has not used them sits; raise **Reverb Level** or **Pitch Level**, and set **Pitch** to the
  shift wanted.

## Licence and credits

MorphFX is released under the AGPLv3 - see `LICENSE-AGPL-3.0.txt`, which sits beside this
guide. The notices a binary must carry, covering JUCE and the VST 3 SDK, are in
`Distribution-Credits.txt`, and `Source-Offer.txt` says where the source of your build is.

## Programs and registers

The program box at the top left holds **18 programs**: Init, the Slapback working program, and
one row for each Lexicon Vortex preset - Reflexion, Atmosphere, Orbits, Centrifuge, Aerosol,
Mosaic, Maze, Duo, Deja Vu, Choir, Shimmer, Sweep, Shadow, Cycloid, Bleen and Fractal - holding
that preset's A and B versions. A program is one complete A/B pair, so choosing a program
replaces both ends at once - and it is heard over the morph **Duration** rather than as a step:
the pair glides from the sound that was playing to the row's, with the curve and the curve
family shaping the way, while Position keeps its value and goes on choosing between the new
row's two ends. Changing program again mid-glide retargets from where the sound has reached.
A selection made before any audio has played - what a host does when it loads a project - lands
at once instead: there is no sound of the old pair to glide from.

The sixteen preset rows are provisional: their values are the sheet's name-derived working
seeds, not a dump from a Vortex, so they are a starting point to edit rather than a claim
about the original. Four settings in each row are chosen from the preset's name rather than
the sheet - the two echo times, the feedback pair, the modulation depth and the filter
cutoff - because the sheet states nothing usable for them; the rest, including mix, path
levels and resonance, comes from the sheet. Those four are set per end, so a row's B version
is the same effect a step further along its name's axis - longer, darker, more modulated,
with the delay lines exchanged - and moving Position travels between the two. The one
verified reading in the sheet - Reflexion's fully dry A mix - stays with the register slot
it was read from, because a factory row that passed the input unchanged would look like a
fault. Later readings will replace the rows and the bank.

A row's echo times can be **divisions of a quarter note at the host's tempo** rather than fixed
milliseconds: where a row carries a division, its echo is the tap divided by that number, so an
eighth-note line is 115 ms at 65 bpm and 62 ms at 120, and a tempo change in the host moves the
repeats while the row plays. A delay you move by hand stops following the row's division until
you load the row again, which writes every line it divides.

**Tap** in the title row sets that quarter note by hand, for a patch with no host tempo or a
host tempo you want to ignore for a moment: press it twice at the interval you want and the
echoes follow what you tapped - a 250 ms tap makes the eighth-note line 31 ms - until the
chosen **Tempo Source** moves again, which takes over.

Each panel has a **Tap Division** list under its routing mode, and it gives that end one
hand-picked division: **Row** leaves the row's own two divisions in charge, and 1/16, 1/8, 1/4,
1/2 or 1/1 gives both of the end's echoes the one note value at the tempo in force. A pick
writes both lines at once, a tempo change moves them together, and the choice is saved with a
preset and with a bank slot. A host reaches the same choice as a parameter, and its write moves
both lines as the list does.

A host sees the same control as **Tap Tempo** in its parameter list, in bpm, and reads it as the
tempo in force: what you tapped, until the host's next change writes its own back. The value is
saved with the project, so a project saved after a tap reopens at that tempo, and a host may
automate it like any other parameter, the newest write winning over the host's own tempo.

Each panel has a **Diffusion** dial beside its routing mode, and it sets how wide that end's
echo will sound: 0 leaves the echo as it was and 1 is the widest smear. The dial is saved with a
preset and with a bank slot, and a morph moves between the two ends' values. The smear is on
the way into the end's line, so the first repeat already carries it and every repeat keeps it;
the echoes stay at their delay time. A host reaches the same value as a parameter.

Each panel has a **Loop Pitch** list in the tap-division row, beside **Loop Colour**, and it sets how far
each repeat comes back shifted: 0 leaves the echo where it is, +12 sends it an octave up on
every pass, so a delay becomes a shimmer, and -12 sends it an octave down. The shift is
stepped over whole semitones, it is saved with a preset and with a bank slot, and a morph
takes the nearer end's value rather than averaging two shifts. The repeats stay at their
delay time plus 50 ms, which is the shifter's own length. A host reaches the same value as a
parameter.

Each panel has a **Loop Colour** list in the tap-division row, beside **Loop Pitch**. Its four
stops are **Clean** at 0, **Warm** at 1/3, **Worn** at 2/3 and **Old** at 1. Clean at 0 leaves
the echo exactly as it is. Old adds soft saturation and a slow tape wobble inside the loop, so
the repeats are softly worn and their pitch wavers; the first repeat carries the colour and
each later repeat is coloured again. The wet sound carries the colour and the dry input is
never changed. The list writes the stop's value, while a host write or a morph may hold a
value between two stops, and the window and the host then name the nearest stop. The value is
saved with a preset and with a bank slot, travels in a register, and a morph glides between
the two ends' values. A host reaches the same value as a parameter.

Each panel also has its own **register** chooser and a **Store** button. The register bank is 32
slots, each holding one effect - its values plus a rate for that end - and choosing
a slot loads that effect into the end at once. The list says what each slot holds: a slot still
carrying the seed the build ships says `provisional`, one at Init says `empty`, a stored
effect shows its two echo times in milliseconds, and a rate that had to be clamped into range
says so on the same line. **Store** writes the current end into the chosen slot and is only
live once a slot is chosen; the slots you never stored keep the preset they shipped with.

The whole bank is also a file of its own (`.mfxb`, described in `docs/Bank-Schema.md`), so a
library can be written once and read into another instance. Each bank has a **name**, and the
name is the file: press the name to type another one, and a new name starts a new file.
**Save bank** writes all 32 slots to `MorpheusFX Banks/<name>.mfxb` in your documents folder,
and **Load bank** reads that file back; the line beside them names the file a press wrote, or
says why a read was refused. A save under a name the folder already holds replaces that bank,
and the line says `Replaced <name>.mfxb` rather than `Saved`. A program load writes a line of
its own at the window's foot, on the strip beside the keys' line, so it shows on every page:
it names what the row that now plays is, A's echo time and A's mix, as `Echo 115.4 ms, Mix
0.62`. That strip's right end holds one message, so the line waits while the window waits for
a CC. The line goes when another control loads a sound: a register's pick or a preset's load
clears it. The list next to the name holds
the banks the folder already has, so a library made last week is a pick rather than a name to
remember; a pick names the bank and does not read it, so a press on **Load bank** is still the
read. The first bank is called `MorpheusFX Bank`, and a name with no letters left keeps that
one. The name, the list and both presses sit under the panels
and go with them while a page is up. A slot you never stored travels as a seed rather than as
a copy: the instance reading the file keeps its own, which is what lets a later build's
readings reach slots nobody stored into. A bank is not a preset: a preset is one pair's
sound, a bank is thirty-two slots with no end named.

A slot is not the same thing as a program row. A slot holds the sheet's effect for that preset,
with a verified reading winning where one exists; a row holds this build's working version,
including the four name-chosen settings. Selecting Reflexion at Position 1 and loading register
slot 1B therefore will not sound identical - by design, and `docs/Plug-in-Followups.md` records
why unifying them would cost the bank its meaning and two reading rules.

The heading over each panel names its end and where that end sits on the morph axis, such as
`A end (position 0)`. A `, provisional` after it means the end is playing a slot that still
holds the seed values the build ships rather than verified readings; storing your own effect
into the slot removes the note.

## Sequencer page

The **Seq** page plays Position from an eight-step pattern. Each step lasts one **Step
Division** - a note value from a sixteenth to two bars - at the tempo in force (the **Tempo
Source** picks the host, clock or tap), and the pattern loops. What starts the pattern is the
host's musical position: with a
playhead that reports one, playback from the top of the timeline sounds Step 1, and a locate
sounds the step that position holds, so the pattern stays with the project. Without a
playhead, turning **Sequencer On** starts at Step 1 and the pattern runs from that moment.
When a MIDI clock with Start, Continue and Stop carries the transport and the host has no
position, the clock's position drives the pattern instead: Start goes to Step 1, Stop holds
the current step, and Continue resumes it.
The eight step rotaries are Positions
from 0 (A) to 1 (B), and the default pattern is a ramp from one end to the other, so arming it
is audible without editing it first. While the sequencer runs it owns Position: the Position
control and a host's automation are replaced in the same block, and the pattern's steps are
what sounds. Turning it off leaves Position on the step it reached.

The page keeps **Step Division** at its left end with **Sequencer On** beside it, then
**Record Gesture** and **Play Gesture**, with the **Tempo Source** list at the row's right
end, a **Snapshots** row of four buttons (A to D) under them, and the eight **Step** dials
across the row below, labelled Step 1 to Step 8 and each set from 0 (end A) to 1 (end B).
Under the Step dials sits a row with **Drift Depth**, **Drift Speed (Hz)** and **Echo
Swing**, with the **Tape Stop** button at its right end. Below that row is the **Echo Gate**
block: its heading, the **Echo Gate On** switch, a **Step Division** list, a hint, and the
eight **Step 1** to **Step 8** switches across the bottom. Below that is the **Reverse Echo**
block: its heading, a short hint and the **Reverse A** and **Reverse B** dials.
The division is a list of note values - 1/16, 1/8, 1/4, 1/2, 1 bar and 2
bars - so a step always lands on a musical length rather than a time. Every dial is a
parameter, so a host can automate a pattern, and the switch, the division and the eight
steps are saved with the project and in a preset, which is what makes a programmed pattern
part of the patch.

## Snapshots A to D

The snapshot buttons are on the Sequencer page and in the Live page's **Snapshots** row,
A to D. Each holds a whole pair:
both ends' values, their routing and module sets, and Position, Curve and Curve Type. A press
on an empty button stores the pair that is playing and lights the button; a press on a lit
button puts its pair back, so four ideas can be tried in turn without losing any of them. A
right press stores the playing pair over a slot, so a pair that moved can be kept where it
was.
The four slots travel in the project, so a reopened project brings its pairs back and each
button is lit again. A preset, a program row and a bank do not carry them, and a project that
never stored one opens with all four dark. Putting a pair back is an edit, so **Undo** returns
to the pair it replaced.

## Live page

The **Live** page puts the controls used while playing on one surface: a large Position dial,
Freeze A and B, Mute A and B, the four snapshots and four assignable knobs. Press **Live** in
the program row or press Alt+5 (Option+5 on a Mac).

The large **Position** dial on the left moves the same **Morph Position** parameter as the
top-row dial, from 0 (end A) to 1 (end B), so a sweep on the Live page and a host's automation
move the same value. On the right, **Freeze A** and **Freeze B** sit in a **Freeze** row, and
**Mute A** and **Mute B** sit in a **Mute** row. They are the same switches as the top row's:
a short press latches, a press held for a quarter second lets go when lifted, and each end's
switch leaves the other end alone. The **Snapshots** row holds buttons A to D, the same four
stored pairs as the Sequencer page's slots: a press on an empty slot stores, a press on a lit
slot recalls, and a right press stores over it.

The four assignable knobs sit below in a two-by-two grid. Each knob has a target list and a
dial. All four start on **None**, with the dial disabled. Open a knob's list and choose a
continuous host parameter; the dial then shows that target's name, writes the host parameter
when turned, and follows a host write back. The list offers **None**, the pair controls
(Morph Position, Morph Curve, Morph Duration, Ducking, Output Trim, Wet Tilt, Drift Depth,
Drift Speed, Echo Swing, Reverse A and Reverse B), and each end's continuous Classic and
Modern controls: delay times, feedback and cross feedback, both LFO rates and depths, filter
cutoff and resonance, mix, Mod FX and Echo FX, envelope and amount, end trim, diffusion, loop
colour, feedback damping A and B, tap delay, tap head, tap feedback and level, reverb decay,
damping, width and level, and pitch and pitch level. Switch and list parameters are not in the
knob list, so a knob is always a dial. Choosing **None** disables the dial again.

A knob target is saved with the project, not with a preset, a program or a bank, so loading a
sound does not replace the four knobs. A project that saved no targets opens with all four on
**None**. A right press on the Live Position dial or a Freeze or Mute switch teaches the same
host parameter as its top-row copy; a right press on an assigned knob teaches that knob's
current target, and the learn ring sits on the Live control.

## Recording a gesture

A gesture is a sweep of Position that the plugin plays again. Its two switches are on the
Sequencer page and in the host's parameter list, so a hand and an automation lane reach the
same pair: **Record Gesture** and **Play Gesture**.

Set **Record Gesture** on and move Position, by hand or by automation. The plugin holds the
position of each block, so the sweep is kept as it was played. Set **Record Gesture** off to
end the capture. Set **Play Gesture** on and the plugin plays those positions over the span
the capture took: a sweep that took one second plays back in one second, at any tempo. The
replay ends on its last point. A switch stays where it was put, so press **Play Gesture**
again to release it, and once more to play the sweep a second time. A new capture replaces the
last one. While a gesture plays it owns Position, and it wins over the
sequencer.

The gesture travels in the project's state, so a project reopens on the sweep it recorded and
**Play Gesture** plays it again. A preset does not carry it, like a freeze: a preset is the
sound, and the gesture is a performance.

## Echo swing

The **Echo Swing** dial on the Sequencer page moves every odd echo repeat later, while the
even repeats stay on the grid the delay already follows. At 0 the echo is straight and the
sound is unchanged. At 1 each odd repeat moves later by half the delay, up to 125 ms. For a
250 ms delay at swing 1 the odd repeats land at 375 and 875 ms and the even repeats stay at
500 and 1000 ms, so each pair still fills two delays. A longer delay stops its odd repeats at
the 125 ms cap: a 500 ms delay at swing 1 has odd repeats at 625 and 1625 ms and even repeats
at 1000 and 2000 ms.

The dial shapes the two main echo paths, A and B. The tap and the reverb do not swing. A
frozen path holds its read head still, so freeze wins over swing. Swing is a pair control, so
a host can automate it and a project saves it; a preset does not carry it, like the tempo
source and the drift dials.

## Tape stop

Hold the **Tape Stop** button on the Sequencer page to slow the wet echoes to a stop. While
the button is held, the echoes fall in pitch and level over 120 ms and then go silent. The dry
sound keeps passing. Release the button and the echoes spin back up over 120 ms and return to
their normal pitch and level. Letting the pointer leave the button or losing the window focus
also ends the hold. From the keyboard, hold Return or space while the button has the ring; let
the key go to end the hold.

The gesture shapes the pair's wet return after the tone tilt and before the dry/wet mix. It
is a pair control, so a host can automate it and a project saves it; a preset does not carry
it, like the tempo source and the drift dials. When released, the sound is unchanged.

## Echo gate

**Echo Gate** on the Sequencer page gates the wet return with a short on/off pattern. Set
**Echo Gate On** to gate the echoes; the dry input keeps passing. **Step Division** sets the
length of each step from a sixteenth to two bars, and the eight **Step 1** to **Step 8**
switches turn each step on or off. An on step lets the wet through and an off step silences
it; each change takes 5 ms, so the gate does not click. The pattern loops with the tempo in
force and follows the same musical position as the sequencer: a host playhead places it on
the timeline, and without one it starts at Step 1 when the gate is on. The default pattern is
on, off, on, off, on, off, on, off, with an eighth note for each step.

The gate sits after **Wet Tilt** and **Tape Stop** and before the dry/wet mix, and it acts on
the pair's wet return, not on one end. At off the sound is unchanged. Each control is a
parameter, so a host can automate it, and the switch, step length and eight steps are saved
with the project and in a preset.

## Reverse echo

The **Reverse A** and **Reverse B** dials on the Sequencer page set how much of each echo
path plays backward. Each dial goes from 0 to 1, with 0 as the default. **Reverse A**
belongs to path A and **Reverse B** to path B.

At 0 the path is the forward echo. At 1 each repeat plays backward: the path reads the block
it has just recorded in reverse order, at the length the delay control names. Between 0 and 1
the path crossfades its forward read into the backward read, so one end can hold a mix of
both tails. A morph does not write either dial: it blends the two returns, so a pair with
path A forward and path B reversed moves from the forward tail to the reverse tail as
Position moves.

Reverse works on delays up to 1000 ms. Above that limit the path stays forward, and when the
delay crosses the limit the reverse amount fades out over 20 ms, so the change does not
click. A short edge fade at each end of the backward block keeps the block boundary from
clicking. Both dials are parameters, so a host can automate them, and both are saved with
the project and in a preset. A preset written before these controls existed loads with both
at 0.

## Morph drift autopilot

The **Drift Depth** and **Drift Speed** dials on the Sequencer page make a held patch breathe.
While **Drift Depth** is above 0, Position moves slowly around the centre it holds, swinging
up to the depth's fraction of half the axis either side. At **Drift Depth** 0.4 the Position
swings 0.2 either side of the centre. **Drift Speed** sets how many swings happen each second,
from 0.05 to 1 Hz, with 0.2 Hz as the default. Moving Position by hand or from the host while
the drift runs moves the centre, and returning **Drift Depth** to 0 puts Position back on that
centre and holds it there. The sequencer, a gesture capture or replay, and a timed glide own
Position while they run: the drift pauses and resumes around the Position they leave. At 0
the autopilot is off and the sound is exactly as it was before the dials existed. The two dials are parameters, so a host can automate them; the project
stores them and a preset does not carry them, like the tempo source.

## Freeze

**Freeze A** and **Freeze B**, under the glide buttons, hold one echo path each: A is the path
the A end sounds as, B the B end's. A frozen path stops taking input and keeps repeating what
it held, while the other path keeps running, so one end can be a sustained texture under a live
one. The frozen path's read head stops too, so the held texture does not drift with the LFO.
A press and hold freezes only while the button is down, which is what a footswitch does: press,
hold, and let go to hear the echo run again. A short press latches the freeze as before, so a
finger still leaves it on.

Freeze is a performance action, not part of the patch: a preset does not carry it and a morph
does not move it. The tap and the reverb sit after the two echo paths: the tap still hears
the input, and the reverb is fed the wet blend that includes the tap, so they keep answering
while an echo path is frozen. Freeze holds the echoes and only the echoes: a frozen end's
loop is stationary, its whole output is not.

## Output trim

**Output Trim** sets the level the whole pair leaves at, in decibels from -24 to 24, and it is
the one control that moves both ends and the dry together. At 0 dB it does nothing at all, so
a patch that never touches it renders exactly as it would without it. It sits beside
**Ducking** on the **Modern** page, and it is one host parameter, so an automation lane can
ride the level of a performance. A preset does not carry it: a document describes the patch
at unity, and the trim is the level the session monitors at. A project saves it.

## Wet tilt

**Wet Tilt** turns the wet return from dark to bright, from -1 to 1. It shapes what the echoes
and the room return, and it never touches the dry input, so a part can sit in front of a warm
echo or a bright one. At 0 the control does nothing at all, so a patch that never touches it
renders exactly as it would without it. The control splits the return at 3 kHz and moves the
two bands by up to 6 dB in opposite directions: at 1 the lows leave 6 dB down and the highs
6 dB up, and at -1 the reverse. It sits beside **Output Trim** on the **Modern** page, and it
is one host parameter, so an automation lane can move the tone of a performance. The tilt is
the pair's, not one end's, and a morph does not move it. A preset and a project both carry it,
so a saved patch keeps its tone. A preset written before the control loads with the tilt at 0,
the flat return it was saved with. **Output Trim**, beside it, is the session's alone. The
tone curve at the foot of the page draws this tilt together with both ends' filters.

## Ducking

**Ducking** lowers the wet while the input is present, by the amount the control holds: at 0 the
wet is untouched, and at 1 it steps fully out of the way as soon as sound arrives, so what is
being played sits forward and the echoes and the room stay behind it. The dry signal is never
lowered. The envelope follower that drives the envelope's modulation hears the input, so the
duck has that follower's own times: it opens in about a hundredth of a second and returns over
roughly a third of a second after the last sound. The echo lines keep the audio they were fed
while the wet is down, so letting go brings the repeats back at the level they would have had,
not at a hole the duck left. Ducking is a pair control, not one end's value - there is one wet
return to lower - and a morph does not move it. The knob is on the **Modern** page, at the right
end of the row that holds each end's **Filter Type** chooser. A host project and a preset both
carry it; Freeze and the previews are performance actions, and neither does.

A host can key the duck from another track. The plug-in has a second input bus, named
**Sidechain**, which is off until the host switches it on and sends a track to it. A signal
there lowers the wet by the same depth the control holds, so the echoes step back for a kick
rather than for the part being played. The plug-in's own input still ducks the wet: the duck
follows whichever is louder. The key is heard by nothing else. It is read for its level, so
the sidechain track does not arrive in the output.

To set it up, in this order:

1. Open the plug-in's bus, or I/O, settings in the host. The place differs: some hosts show it
   in the plug-in window, some on the track's routing page, and some ask for the key at the
   plug-in's insert.
2. Switch on the input bus named **Sidechain**. It is off when the plug-in loads.
3. Send the key track to that bus: a sidechain send from the kick's track, or a route into the
   plug-in's second input. A mono key and a stereo key both work.
4. Play both parts together. The kick lowers the wet, and the kick is not heard in the output.

Some hosts give an effect no sidechain input, or no menu to switch one on. There the plug-in
keeps the bus off, and the duck answers the plug-in's own input as it always did.

## Routing modes

Each end has a **Routing Mode**: **Stereo** leaves each channel as it arrived and is what every
patch before the control played; **Ping-pong** returns that end's repeat on the other
channel, so the echo answers from the far side and the one after it comes back to the first;
**Mono** sums the two channels of the return, so the end sits in the middle. The mode is the
end's own, so A and B can route differently, and a morph switches from one to the other
halfway rather than sliding through a routing that does not exist. It applies to what the
delay paths return, not to the tap or the room, which keep their own placement; a Stereo end
is bit-identical to the same
patch before the control existed. The list sits in each panel under the envelope pair, and a
project and a preset both carry it. Freezing an end suspends its mode: a frozen loop makes no
new repeats, and the mode decides where a new repeat returns, so the crossing stops where it
was - the repeats ping-pong already placed stay on the channels they reached, and the first
repeat after the freeze lifts crosses again. A frozen Ping-pong end is therefore not a Stereo
end: it holds the loop ping-pong wrote, in place.

## End trim

Each end has an **End Trim**: its own level in decibels, from -24 to +24, with 0 dB at the
centre. It answers the pair whose ends are not equally loud - a darker end with less feedback,
an end mixed further back - so the two can be brought together and a morph between them moves
only the difference that was wanted. The trim scales the end's whole wet return, both delay
paths, the tap and the room, and never the dry, so it reads as the end's own output level
rather than as a second Mix. It is program data like the panel's other values: A and B each
carry their own, a project and a preset both store it, and a morph glides between them. At
0 dB the engine skips the multiply, so an untrimmed end is bit-identical to the same patch
before the control existed. The dial sits at the right of each panel's routing row.

## Turning the effect off

There is a switch at the right of each end's heading - **Mute A** and **Mute B** - and an
**Effect** switch at the top left of the window. An end's switch turns that end's return off
while the other end keeps playing, so a pair can be heard one side at a time; the Effect switch
puts both ends there at once, which is the whole effect off, and the dry input passes through
untouched. The switches are performance actions rather than patch values, like the freeze
switches: a preset does not carry them and a morph does not move them, though the project's own
state keeps what they were set to. An end that is off keeps running its delay line, so turning
it back on brings back the repeats that were playing rather than an empty line. The tap and the
room belong to the pair rather than to one end, so one end muted leaves them playing and only
both ends off takes them away.

A switch silences one end's return; it does not solo the other. Position still weighs the two
ends, so turning one end off at a position between them takes away that end's share of the wet
and leaves the other at the weight it already had - the total gets quieter by that share, which
is the switch doing what it says rather than the patch changing. At either end of the travel
the weight left over is the end that is muted, so Position 0 with A off or Position 1 with B
off leaves none of either end's return: what is left is the dry, plus the tap and the room if
the patch uses them. To hear one end at full level on its own, use **Hear A** or **Hear B**
(with that end switched on): the preview holds that end without touching Position, so the
other end keeps its share for when the preview lets go.

An end's switch sits on that end's panel, next to the heading that names it, so it is part of
the surface it belongs to: when the **Matrix**, **Modern** or **Seq** page takes the panels'
place, the two per-end switches go with them. The **Effect** switch stays on every page, because
the pair's on/off state is not one page's - and it is the one that turns the whole effect off.
The window has no width left for two more switches beside it: the copies, the tap and the meter
fill the title row. A host's own automation lane reaches either end's switch on any page, since
both are parameters.

## Scramble

**Scramble**, at the top right of the **Modern** page, draws a new patch: both ends'
Classic and Modern values and the module set they share, with the routing cleared. It is
a patch, not a performance: the position, the curve, the durations, the duck depth, the
sequencer's pattern, Freeze and the previews keep their values, so a scramble re-colours
the pair where it stands. The draw is constrained rather than free - every value lands
inside its control's range, a stepped control lands on one of its choices, and the module
set is one the engine can build at the current format - and it is the same patch for the
same seed on every computer. Each press takes the next seed from the processor, so a
session's presses form a sequence and the first patch of every session is the same one; a
project saves the patch a press produced, not the seed.

**Near**, beside **Scramble**, draws a variation near the patch that is playing rather than a
new patch: a fresh draw blended one quarter of the way into the pair. Each continuous value
moves at most a quarter of its travel toward the draw - a quarter of the range on a linear
control, and the same quarter in logarithmic travel on a frequency control. A stepped choice
keeps its value, each routing cell moves a quarter of its weight toward zero, rounded to a
whole percent, and each end keeps its module set. The pair's own controls keep their values,
as they do for a scramble. A near draw is an edit, so **Undo** puts the pair back, and each
press takes the next seed from the processor, so the same seed on the same pair draws the
same variation.

## Presets

**Export** writes the current A/B pair to a `.mfxp` file; **Import** reads one back. Export asks
what to write - **Whole pair**, **End A only** or **End B only** - and starts in the preset
folder with a name to match (`MorphFX.mfxp`, `MorphFX-A.mfxp`, `MorphFX-B.mfxp`); a name typed
without the extension gets it, an existing file is only replaced after the dialog's warning,
and the file just written becomes what the strip shows. A preset is the whole pair: the
Classic values of both ends, the Modern controls, the module sets, the matrix cells, both of
the morph's durations - the milliseconds and the beat length - the sequencer's pattern, the
pair's duck depth and its wet tilt, and it carries a version so older files still load.
**Export** can also write one end on its own; importing that file asks which end to write it
into, so a B
end saved for another patch can become this patch's A without a copy, and only that end
changes - the other end, the position and the two durations stay as they were. The format is
documented in the source download, in `docs/Preset-Schema.md`.

Under the program row is the **preset browser**: the presets in `MorpheusFX Presets` in your
documents folder - `%USERPROFILE%\Documents\MorpheusFX Presets` - with the current preset's
name between two arrows. The arrows step through the folder and wrap at either end, and
pressing the name loads what it shows, so recalling a preset in a session is one press rather
than a dialog. The folder is read again on each step and after an export, so a file dropped
into it appears without a restart, and one deleted from it goes. **Undo** and **A/B** sit at
the strip's right end. A file the plugin cannot read is not listed, and a one-end preset asks
which end to write it to when it is loaded, as Import does. **Export** starts in that folder,
so a preset written with its default name becomes a row; a preset saved anywhere else still
opens with **Import**. There is no delete button: a preset is a file, removed in Explorer.

The strip can search and file the library too. Press the preset name a second time and a box
opens over it, holding the words the strip is showing. Type words and press Return: the arrows
then step only the rows that hold every word, and the name still loads the row it shows. A word
matches a preset's name or its tag; `#word` reads the tag alone, `*` keeps the favourites only,
and no words show the whole folder again. While the words are on, the strip names them before
the row, like `#space: Pad`, and the tooltip says them too, so a search never looks like the
whole folder. Escape leaves the words as they were. A right press
on the name marks the preset it shows as a favourite, and a second right press clears the
mark: a favourite shows a star before its name. The tags and the marks are kept in
`Preset-Index.txt` beside the presets, so a preset file itself never changes and travels as the
sound alone.

A whole pair you save gives the pair a row of its own in the program list, named after the
file and after the 18 rows. That row is the pair the file holds, so it plays without reading
the file again, and a project saved with it open comes back with the row and its sound. One
rule covers the rest: a whole pair, saved or imported, names the row after its file, and
anything that takes the pair from somewhere else ends it. That means a factory program, a
two-file pair, a scramble, a near draw and the import of one end all remove the row, because
the pair is then not the file's.

The row is this window's. A host's program menu keeps the 18 rows, because a VST3 host reads
that list once, when it loads the plugin, and no call tells it of a row added later. Choose
the row in this window, not in the host's preset menu.

**Two files**, beside the browser, loads two presets as the pair: the first file becomes end A
and the second end B. Each file becomes the sound it plays at its own position, so a preset
saved at B contributes its B end rather than its A end, and a one-end file lands as it stands.
The pair's Position, Curve, both durations, the sequencer and the echo gate stay as they are, so a load moves
no blend and stops no pattern. While such a pair is loaded the program list shows **Two files**
instead of a row, because no program names it; picking a program row, loading any preset,
undoing the load, a compare swap that brings another pair back, a scramble or a near draw puts
a row's name back. The row is the window's own, so the host's program list does not change.

Saving the host project stores everything too, so a reopened session comes back as it was.

## Undo and A/B compare

**Undo** puts the pair back as it was before the last edit: both ends' values, their routing
and their module sets, and Position, Curve and Curve Type with them. One turn of a rotary, one
drag on a routing cell, one choice in a list and one switch in the module chooser are each one
edit, and a copy, a swap, a capture, an import, a scramble, a near draw and an A/B swap are
each one edit, so a press after any of them puts the pair back; a second press steps further
back, sixteen edits deep. A right press on **Undo** lists the steps it can reach, newest first, each named
by the control or the press that made it: press a line to put that pair back. The line and
the ones after it go from the list, because those edits were made to a pair the restored one
replaces. A value a host
wrote through automation is not an edit the plugin saw the start of, so Undo does not put that
back - move the control in the window, or reload the project. Loading a project clears the
history.

**A/B** compares an edit with the pair it replaced. The first press stores the pair and leaves
it playing; play on and edit, and the next press swaps the two, so the sound you had is back
and the one you made is in the slot. Press again to return to the edit. The swap carries
Position and Curve with the pair, so the stored sound comes back where it was stored rather
than at whatever point of the morph the edit was made in, and the press after it moves the
axis back with the edit. The button is lit while a pair is stored and goes dark when a project
load clears the slot, so it never shows a comparison that is no longer there. The slot belongs
to the instance rather than to the project or a preset, and a swap can be undone like any
other edit.

## Matrix page

The matrix routes the four modulation sources - LFO 1, LFO 2, the envelope follower and the
drawn row - to nine destinations per end, named across the top of each block in this order:

| Column | Destination |
| --- | --- |
| 1 | LFO Depth |
| 2 | LFO 2 Depth |
| 3 | Feedback A |
| 4 | Feedback B |
| 5 | Cross Feedback |
| 6 | Filter Cutoff |
| 7 | Echo FX |
| 8 | Mod FX |
| 9 | Position |

Position is the pair's own axis, so a cell there moves the morph itself: a slow LFO row
sweeps the sound from one end to the other, and the follower row can push it away while a
part plays. The other eight are the same the envelope can be pointed at, and the two forms
add: the panel's own **Envelope**, **Envelope Destination** and **Envelope Amount** move one
destination from the follower, and a matrix cell moves a destination by its own percent, so
what a destination receives is the sum of both.

The page holds two blocks of the same grid, end A's above end B's, with the sources down the
left - LFO 1, LFO 2, Envelope and Random - and the nine destinations across the top of each
block. **Random** takes a new level between -1 and 1 every 10 ms, so a cell there adds
movement with no beat. The level follows the audio's own time, not the host's buffer size, so
a patch moves at the same speed in every host. A buffer longer than 10 ms keeps the level it
started with and skips the ones inside it. The level comes from the engine's 64-bit count of
steps, so the sequence repeats only when that count wraps, which is about 5.8 billion years: a
patch does not loop in a session. Two runs of a patch sound the same. The cell's
percent still bounds it.
To route, drag a cell's bar right for a positive weight or left for a negative one: the
number drawn in the bar is the percent of that destination's span the source moves it, from
-100 to 100 in steps of one, and 0 is no routing at all. The engine reads the cells every
block, so a drag is heard while it happens; a whole drag is one edit for **Undo**, and a host
project and a preset both carry the grid.

The grid is per end, so A's routing and B's routing can differ, and a move between them takes
the weights with everything else: cells are program values like the panel's, so a morph
travels from A's routing to B's rather than switching at the end of the travel. It is not a
parameter list, so a host cannot automate a cell: a preset and the project are how a routing
travels from one session to the next.

## Modern page

Thirteen further controls per end. The modules they belong to can be left out of the engine:

| Control | Range | What it does |
| --- | --- | --- |
| Damping A / B | 200 to 20000 Hz | High end lost on each repeat. |
| Tap Delay | 1 to 500 ms | Interval of the tap head. |
| Tap Head | 1 to 500 ms | Offset of the tap head from the main delay. |
| Tap Feedback | -0.9 to 0.9 | Feedback for the tap head. |
| Tap Level | 0 to 1 | Level of the tap head. |
| Filter Type | Low-pass, High-pass, Band-pass | Which filter the cutoff and resonance drive. |
| Reverb Decay | 0.2 to 20 s | Length of the reverb. |
| Reverb Damping | 200 to 20000 Hz | High end lost in the reverb. |
| Reverb Width | 0 to 1 | Stereo spread of the reverb. |
| Reverb Level | 0 to 1 | Amount of reverb. |
| Pitch | -12 to 12 semitones | Transposition applied to the echoes. |
| Pitch Level | 0 to 1 | How much of the shifted signal is heard; 0 bypasses it. |

Each end gets a block of twelve dials, six to a row and in the table's order: **Damping A**,
**Damping B**, **Tap Delay**, **Tap Head**, **Tap Feedback**, **Tap Level**, then **Reverb
Decay**, **Reverb Damping**, **Reverb Width**, **Reverb Level**, **Pitch** and **Pitch Level**.
They are labelled with the end they belong to and the unit, so a dial reads
`A: Damping A (Hz)`. An end carries a damping for each of its two delay lines, which is why
its block has both; the **Filter Type** chooser for each end is the thirteenth control, on the
row below the blocks.

That row also holds the pair's three knobs at its right-hand end: **Ducking**, described above;
**Wet Tilt**, the tone of the whole wet return; and **Output Trim**, the level the whole pair
leaves at.

Under the controls sits the **module chooser**: a line naming what the engine is running,
then one switch per module (Delay A, Delay B, Cross Feedback, LFO, Filter, Tap Delay, Reverb,
Pitch) for each end, four to a row. A module switched off is not allocated at all, so a patch
that leaves the reverb and the shifter out never pays for them. Switching one is an edit:
**Undo** puts the set back, and the switch with it.

The switches are followed by one line holding both ends' figures, A on the left and B on the
right, each starting with its end's letter. Each figure gives the bytes its set takes and the
ceiling it is measured against at the format in force. The pair's own figure below does the same for both ends against the budget a
change of set may use. A switch that would break a rule is refused, and its figure line says
why in place of the memory: no modules at all, cross feedback without both delay lines, the
LFO with no delay to modulate, or a set that would not fit the budget. Nothing changes when a
press is refused, and the next set that is accepted clears the message.

At the foot of the page, under the pair's figure, is the **tone curve**. It draws the tone
each end's filter and the pair's **Wet Tilt** give together, as two curves: blue for end A and
orange for end B. The line runs from 20 Hz to 20 kHz across and from -24 dB to +24 dB up and
down, with a line at 0 dB and one at each 12 dB step. A low-pass at 400 Hz slopes down toward
the right; a high-pass slopes down toward the left; and a bright tilt lifts the right side
while it lowers the left. The curve has no words in it and no control of its own. It follows
the filter and tilt values as they change, whether from a hand, a host's automation or a
loaded program or preset, so it always shows the tone that is playing.

The line above the switches names what the engine is running: `Playing A and B` while the two
ends share a set, `Playing A` or `Playing B` while they differ, and `Changing to B` during the
short crossfade a set change makes. It is a readout; the switches are where a set is chosen.

## Using it in a host

The plug-in is a VST3 or CLAP effect with one main bus in and one out, mono or stereo with
the two matching, a second input bus for the duck's key (described under Ducking, with the
steps to set it up), and a MIDI input for a learned CC, a program change and a note-on that starts the
pair's glide (see Morph). The sound itself is driven by the audio, the host's transport and
its parameters; a note-off does nothing. It reports no latency while the pitch shifter is idle
and 50 ms once a **Pitch Level** above 0 engages it, so a host's delay compensation stays in
step.

A mono track plays the same patch as a stereo one at the same level. On a steady tone, the
plugin loaded for one channel reads 1.00x of one channel of the stereo load, so a mono track
is not quieter and keeps the whole patch.

- **Parameters.** The dials and the switches are parameters with the names the window
  shows, and so are the seven lists that pick a value: Curve Type, Filter Type, Routing Mode,
  the envelope's destination, Step Division, Echo Gate Step and Tempo Source. A per-end control is prefixed
  with its end, so a host's automation list holds `A: Delay A`, `B: Filter Cutoff`,
  `A: Pitch Level` and so on. The pair's controls are unprefixed: Morph Position, Morph Curve,
  Morph Curve Type, Morph Duration, Morph Beats, Preview, Tap Tempo, Tempo Source, Sequencer
  On, Step Division, Steps 1 to 8, Freeze A and B, Mute A and B, Ducking, Wet Tilt, Output
  Trim, Record Gesture, Play Gesture, Drift Depth, Drift Speed, Echo Swing, Tape Stop, Echo
  Gate On, Echo Gate Step, Gate Steps 1 to 8, Reverse A and Reverse B. The matrix cells and the
  module sets
  are the exceptions: the preset and the project carry them, a host lane cannot.
- **Programs.** In a VST3 host, the 18 programs are the host's program list too, so the
  host's preset menu and this window's program box change the same thing. CLAP has no host
  program list; in a CLAP host, use the window's program box or the preset browser. A program
  can be renamed, and the row keeps the name: the new name shows in the program box and
  travels with the project, and the sound behind it does not move. An empty name gives the
  row back the name MorphFX ships. A pair saved as a document adds one more row, named after
  the file - see the next section.
- **Renaming a program.** Press the program box a second time. A name box opens over the
  program box with the row's name in it, all selected. Type a new name and press Return, or
  press Escape to leave the name as it was. The name of the row that plays changes, not the
  selection: the sound and the strip's widths stay where they were. A rename made in the
  host's own preset list is the host's: VST3 has no call that carries it to a plugin, so the
  host's list can show a different name from this window's box. The row a saved document adds
  is renamed the same way, and there an empty name leaves the name as it was, because the
  document still holds the row. To end that row, put the keys on the program box and press
  Delete: the row goes and the pair plays on, because the row is a name for the sound and not
  part of it. A program change, a scramble or another load ends it too.
- **Automation.** Any parameter can be automated. A stepped one - Curve Type, Preview,
  Routing Mode, Filter Type, the envelope's destination, Step Division, Echo Gate Step,
  Tempo Source - takes the nearer choice rather than passing through what lies between, and a value a host writes
  is not an edit Undo can put back.
- **Sample rate.** A patch keeps its level at another rate: on a steady tone, every factory
  end is within 1 dB of its 48 kHz reading at 44.1 and 96 kHz, with its own modulation and
  the moving read that comes with it.
- **Tempo.** The **Tempo Source** list chooses the host, a MIDI clock or the tap for the
  tempo in force. The VST3 format does not carry MIDI clock or Start, Continue and Stop. The
  **Tap Tempo** parameter reads the tempo in force, so a project saved after a tap reopens at
  it, and the chosen source's next update takes over again. Tempo Source is saved with the
  project and a preset does not carry it.
- **Saving.** The host's project stores the whole pair, the Modern controls, the matrix, the
  sequencer, the echo gate, the reverse echo, the module sets, the tempo source, the drift
  autopilot, Echo Swing, Tape Stop and what the performance
  switches were set to, so a reopened session is as it was. Loading a project clears the Undo
  history and the A/B slot.
- **Bypass.** A VST3 host's bypass takes the plug-in out of the chain; the **Effect** switch
  inside the window is the softer version that keeps the delay lines running.

## MIDI learn

A controller can move any control the plugin shows. Point at a control and press the right
mouse button: the plugin waits for the next CC, and the first one that arrives belongs to that
control from then on. While it waits, a line at the foot of the window says **Waiting for a
CC: Delay A**, and a ring marks that control, so a press that worked cannot look like one that
missed. The line then names the CC for three seconds, as **CC 23: Delay A**. A second right
press takes the CC away, and the line goes with it. The learned CCs travel with the
project, so a reopened set moves the same controls, and a CC nobody taught does nothing.
The plugin asks the host for a MIDI input, so the track has to send MIDI to it for a CC to
arrive.
