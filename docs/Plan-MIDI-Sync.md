# Plan: MIDI sync

Written 2026-12-14. This is a new row, not one of the six the brainstorm still holds. It plans
the tempo and the transport the plugin takes from MIDI clock, so a player whose host sends no
playhead still gets delays locked to the beat. Nothing here ships by being written: a slice is
done when a measurement in `adapter/Tests/` fails without it.

## What sync means here

A MIDI clock is 24 messages per quarter note, sent by a drum machine, a hardware sequencer or a
DAW. The plugin read three MIDI messages before this plan: a taught CC, a program change and a
note. It did not read the clock. So a player with a clock and no playhead got a free-running
delay, and a player with a clock and a playhead got the host's tempo, which is right.

The feature is: the plugin takes its tempo from a source the player chooses (M3), and its
transport from the clock's start, continue and stop. It adds no sound. A patch with no clock
arriving renders as it does today.

## Where the plugin is

The tempo path exists and is measured. A host's playhead writes `m_hostBpm`; a tap writes
`TapTempoBpm`; both hand a value to `m_pendingBpm`, and the message thread resolves the row's
divisions at it. The block resolves its own copy for the render that follows. The transport is
`applyTransport()`: the host's ppq and playing flag when it has them, `clearTransport()`
otherwise. The sequencer and a duration in beats follow that transport.

So the work is a reader and a source, not a new tempo path. The clock's tempo enters where the
playhead's does, and the clock's position enters where the playhead's does.

## Rules, stated before the work

1. The host's playhead wins. A clock is used when the host reports no tempo. A tap is a manual
   override that holds until the next host tempo or the next clock. M3 replaces the automatic
   tempo choice with Tempo Source: Host ignores the clock's tempo, Clock ignores the host's
   tempo, and Tap ignores both for tempo. Transport stays rule 5's.
2. The block measures the clock in samples, not in wall-clock time. The sample rate is exact and
   the OS clock is not: the tempo is `60 * sampleRate / (samplesPerClock * 24)`.
3. The tempo is the mean of the last 24 intervals, one beat. A new value resolves only when it
   differs from the tempo in force by more than 0.5%, so a steady clock does not rewrite the
   divisions 24 times a beat.
4. No clock for one second holds the last tempo in force. It does not fall to 0, and it does not
   fall back to the host's.
5. Start sets the plugin's own ppq to 0 and plays. Continue resumes. Stop freezes. The ppq
   advances 1/24 beat per clock, and the engine takes it only when the host has no position.
6. The block records; the message thread resolves. This is the split the playhead already uses,
   because `setValueNotifyingHost()` is not for the audio thread.
7. With no clock, the render is the pin: `cf6591b260cd19ed`, bit-identical.

## Slices

| Slice | Change | Proven by | Size |
| --- | --- | --- | --- |
| M1 | The clock reader and the tempo | HostCheck: 24 clocks at 120 bpm make a picked quarter-note echo 125 ms, 240 bpm 62.5 ms, and silence holds the last tempo; RenderCheck stays bit-identical | S |
| M2 | Transport and the plugin's own ppq | HostCheck: a start plus clocks advances the sequencer one step per beat, a silent gap holds it, a new start resets it, stop freezes it, continue resumes from the stop, and a host playhead with a ppq wins until it is gone | M |
| M3 | A source switch: host, clock or tap | ParamCheck: the switch is stepped and survives a save; HostCheck: a clock is ignored while the switch says host | S |

M1 landed on 2026-12-14. The block counts the frames between clocks, keeps the mean of the last
24 - one beat - and the message thread turns it into a tempo when the playhead has given none,
resolving only on a move of more than half a percent. `HostCheck` reads `start 230.8 ms, 120 bpm
125.0 ms, 240 bpm 62.5 ms, after silence 62.5 ms` and `clock=ok`, and the render pin did not
move. It also sends 25 jittery clocks, gaps six frames either side of 1000, and reads `0 echo
moves, 125.0..125.0 ms` and `clockjitter=ok`; with the 0.5% gate removed the same clocks make
24 moves and the check fails. The check drives the processor itself: the VST3 wrapper drops
system real-time messages, so a clock sent to the hosted plugin never arrives. That is the risk
the next slice must weigh.

M2 landed on 2026-12-15. The block reads start, continue and stop, keeps the plugin's own ppq
as a count of clocks from the last start (1/24 beat each, so the count is exact), and
`applyTransport()` gives it to the engine when the host's playhead has no position. A stopped
transport now holds the sequencer at its position, where the free sample clock used to run on.
`HostCheck` reads `half 0.000, 1 beat 0.125, restart 0.000, stopped+clocks 0.250, continue
0.375, host 0.625, clock again 0.375` and `clocktransport=ok`. It drives the processor itself
for the same wrapper reason M1 does.

M1 came first, because it is the whole claim and it needs no new parameter. M2 was the
transport: the engine's transport was the host's alone, so the plugin needed a ppq of its own
that the block advances and the engine reads. M3 came last: it lets a player choose the host,
the clock or the tap, even while the host sends a tempo.

M3 landed on 2026-12-15. The switch is `Tempo Source`, parameter 62, a stepped session control
with Host, Clock and Tap and a default of Host. Host ignores the clock's tempo; Clock ignores
the host's tempo; Tap ignores both tempos. A tap parameter write still holds an override until
the chosen source moves again. The switch is saved with the project state, not with a preset,
so the schema stays at 20 (Loop Pitch); its home is the list at the right end of the Sequencer
page's control row. `HostCheck` reads `midi source: host 125.0 ms, host with clock 125.0 ms,
clock with host 166.6 ms, clock after host move 166.6 ms, clock move 83.4 ms, tap 125.0 ms, tap
held 125.0 ms, host again 250.0 ms` and `source=ok`. M1 now selects Clock; M2 and the standalone
wiring check keep the default Host because clock transport still follows rule 5 for every
tempo source. `clock=ok clockjitter=ok clocktransport=ok` stay green. `ParamCheck` reads
`tempo source: Host / Clock / Tap / between Tap` and `source=ok`, and the id golden now holds
100 host parameters. `ProgramCheck` measures the list at the row's right end: label 102 px at
494, box 98x26 at 496,57, inside the page and clear of Play Gesture and the hint. It writes
and follows parameter 62, the sequencer tab walk holds 17 controls and contrast holds 486
words.

## Costs and risks

- `HostCheck`'s `processAll()` passes an empty `MidiBuffer`. M1 needs a variant that carries
  MIDI, which is a small change to the harness and the first thing M1 does.
- The VST3 wrapper drops system real-time messages. It turns MIDI into VST3 events, and VST3
  has no event for a clock, so a clock sent to the hosted plugin never arrives. M1's check
  drives the processor itself for that reason, and the guide must say which formats carry a
  clock. This is the risk that decides whether M1 is worth a player's time.
- Many hosts do not route clock to a plugin. The fallback is today's behaviour, and the guide
  must say so plainly, or a player will read silence as a fault.
- A clock that jitters, or a device that sends 48 clocks per beat, would move the tempo on every
  interval. Rule 3 is the guard, and its 0.5% is a number the check pins.
- The clock arrives on the audio thread at 24 per beat. The reader must not allocate, and the
  resolve must stay on the message thread.

## Not in this plan

| Item | Why it waits |
| --- | --- |
| MIDI timecode | It is a position, not a tempo, and no delay needs it. |
| Song position pointer | The sequencer needs a start, not a bar number. |
| Clock output | The plugin produces no MIDI, and a follower has no reason to lead. |
| A division per clock source | The row's divisions already relate the two lines; a second set would be a second row. |

## How a slice lands

The four steps in `docs/Feature-Plan-0.3.md` hold without change: a measurement that fails
today, the change with the guide and this table in the same commit, the pinned numbers that
move, and a green `checks.yml` with the benchmark's table in its log.
