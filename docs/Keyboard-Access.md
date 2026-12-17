# Keyboard access: the plan

Written 2026-12-09, after `v0.2.0`. This is the old plan's slice 6.3 and the follow-ups' item 9,
split into pieces small enough to land one at a time. The audit comes before the names: what
cannot be reached with a keyboard cannot be described to a screen reader either, so reach comes
first and labelling second.

## What is wrong today

The editor is drawn from JUCE components - rotaries, lists, buttons - but nothing in it takes
keyboard focus. `juce::Slider` calls `setWantsKeyboardFocus(false)` in its own constructor, so
no rotary can be reached at all; the buttons and lists could be, but the editor never moves
focus to one, never draws where the focus is, and never handles Tab. A player who cannot use a
mouse can change nothing in the window. The host's generic parameter list is the only route,
and it names parameters rather than the panel a player is working on.

Two details decide the design. A VST3 editor receives keys only while it holds focus, and a
host keeps several keys for itself (Tab in some, space everywhere, Ctrl+Z for the host's undo),
so the keys chosen here are the ones a host does not take. And every surface is measured by
`ProgramCheck` offscreen with no window, so the focus model has to work without a peer: the
editor holds the current stop itself and asks the component for focus as well, rather than
reading focus back from the window.

## Slices

| # | Slice | Change | Proven by | Size | Status |
| --- | --- | --- | --- | --- | --- |
| K1 | A focus model | Every control takes focus; Tab and Shift-Tab walk the surface in reading order and wrap; opening the window puts the keyboard on the first control; a mouse press moves the stop there too | ProgramCheck: a six-stop walk starts in the top rows and never goes up or left, a backward step returns, both wraps hold, Tab alone visits every control on the page showing, a press moves the stop, and a press on a label moves it to the named control | M | done |
| K2 | A ring that shows where the keyboard is | A 2 px high-contrast outline over the focused control, drawn after the children so nothing covers it | ProgramCheck: 600 ring pixels inside the focused control, 0 after the keyboard moves on | S | done |
| K3 | Steps a keyboard can use | Plain arrows keep the parameter's own step; Shift+arrow takes ten of them, Page Up and Page Down a tenth of the range, Home and End the ends | ProgramCheck: an arrow up one step, Shift ten steps, Home and End the ends, Page Down a tenth, and Ctrl+arrow refused | S | done |
| K4 | Page keys | Alt+1 to Alt+5 show Classic, Routing, Modern, Sequencer and Live and put the keyboard on the page's first control | ProgramCheck: each key shows its page and lands inside it - Alt+2 on `matrixA_0_1`, Alt+3 on `scramble`, Alt+4 on `37`, Alt+5 on `livePosition`, Alt+1 back on `52`, and the five characters a Mac types for Option+1 to Option+5 showing the same five pages | S | done |
| K5 | Buttons, lists and the browser from the keyboard | Return and space press a focused button, a list takes the arrows, and the browser's name loads the document under it | ProgramCheck: Return and space press the page button, an arrow walks the program list both ways, and a preset the check wrote loads from Return on the browser's name | S | done |
| K6 | Type a value | A digit or a letter on a focused rotary opens its value box with that character in it; Return commits and Escape abandons, which the box already does | ProgramCheck: a digit opens the box holding that digit, and the typed delay is the value the parameter holds | M | done |
| K7 | Names for a screen reader | Each control answers with a title and a description that name the end and the value, through JUCE's accessibility handler | ProgramCheck: the handler's title for four rotaries, a button, four lists and a matrix cell, each list's description naming its item and following a pick, and a rotary's and the cell's description carrying the value and range and following it | M | done |
| K8 | Shortcut policy | Only keys a host does not own: no Ctrl+Z, no space, no F-keys. Undo, A/B and the copies stay buttons, reached by Tab | ProgramCheck: eleven host keys and plain space, on a rotary and on a button, none consumed and nothing moved; the guide's key table | S | done |
| K9 | Discoverability | A one-line hint on the first run and a keyboard section in the guide, so the keys can be found without this file | ProgramCheck: the line is up when the window opens and names Tab, Alt+1 and Alt+5, its tooltip names the guide's Keyboard section, the first key that works takes the line away, the line clears every control in the window by 2 px (read as one lowest bottom, so all five pages are covered), and its height holds its font; the guide's Keyboard section | S | done |

K1 to K3 land together because a focus the player cannot see, or cannot move a value from, is
not reach (K2 and K3 are cheap once K1 exists). K4 to K6 are the rest of the surface. K7 is the
screen-reader half and depends on K1 being complete for every control. K9 is last so it
describes keys that exist.

## Where the proof ran

Pull request #6 merged this plan as `ef59e4d`, and its two jobs ran the facts on two systems,
not only on the Windows machine this file was written on:

- **Windows, `checks`:** pass, 11m 28s. The job builds the plugin and the checks, then runs
  `MorphFXProgramCheck` there.
- **macOS, `mac`:** pass, 13m 59s. The job builds Release and runs `MorphFXProgramCheck` on
  macOS: 294 facts, 0 failures, `RESULT progbox=ok`. That run is the one that says the page
  keys reach a Mac: `option page keys: 0 -> 52, 1 -> matrixA_0_1, 2 -> scramble, 3 -> 37`.
  The key line measured the same there: `top 750, lowest control at 748, daylight 2`.
- Signing, notarising and publishing were skipped on that run: there is no tag and the six
  secrets are unset. The unsigned zip was packaged and kept.

What these runs do not prove: no hand has pressed Option with a digit on a Mac, because the
check builds those key presses; no screen reader has read the window; and the signing path
still has no run with the secrets.

## Try a screen reader by hand

The facts read JUCE's accessibility handler; they do not say what a reader speaks. This is the
short run to do that by hand, once with NVDA and once with VoiceOver.

1. Open the standalone. Turn the reader on: NVDA with Ctrl+Alt+N, VoiceOver with Command+F5.
2. Press Tab until the control in the table below has the ring.
3. Listen for the title, then the description. The order and the extra words differ between
   readers, so look for the words rather than a whole sentence.
4. On the rotary and the cell, press Right arrow three times. The description should follow the
   value, and the reader should not go on saying the old one.

| Where | Title | Description |
| --- | --- | --- |
| A end, Delay A (ms), a rotary | `Delay A (ms)` | the value and its span, as `505.00, from 0.00 to 2000.00` |
| A end, Envelope Destination, a list | `Envelope Destination` | `One of 9 choices, now None`, or the destination the end plays |
| Title row, Effect, a button | `Effect` | `Turn the whole effect off; the dry input passes untouched` |
| Routing page, the LFO 1 row, a cell | `LFO 1 to LFO Depth (A)` | the value and its span, as `0, from -100 to 100` |

Every control also answers with its kind - slider, combo box, button - and that word comes
from the control's role, not from the window. Press Alt+2 for the Routing page, since the
cell is not on Classic.

A pass is every row saying its title and its description, and the two moving descriptions
following the value. A fail is a row that says nothing, says `unknown`, or reads the panel's
label instead of the control's own words. Write down the reader, its version and the row that
failed; that is the note this plan is missing.

## How focus is ordered

A stop is any visible child that wants keyboard focus. The order is reading order: the top of
the control first, then the left of it, so the whole window reads left to right and top to
bottom - title row, program row, preset row, morph row, the edit buttons, the page selector,
then the surface that is showing. The list is rebuilt at every step, so a hidden page's controls
are not stops and a page change moves the keyboard to the surface it just showed. The order is
measured from bounds, not kept by hand: a slice that moves a control moves its stop with it,
which is the property the lane and the panels already rely on.

## What this plan does not do

- No visual theme change, and no high-contrast theme. The contrast work is the ring and the
  4.5:1 floor every drawn word now meets (Plan 5.1); a high-contrast theme is a separate
  choice no check here asks for.
- No music keyboard input, no MIDI learn. Both are Phase 4 of `docs/Feature-Plan-0.3.md`.
- No reordering by a player: one reading order, the same on every open.

## Why the ring is drawn by the editor

The rotaries already use a look and feel, but buttons and lists do not, so painting in one
place would still cover one control type. The editor draws the outline in
`paintOverChildren()`, after every child has drawn: one function, one colour, every control
type, and a reading `ProgramCheck` can take by painting the window into an image.

## What K1 to K3 found

Three things in the way, each one a check that failed first:

- **Two mouse listeners.** The editor is a Component, and a Component already is a
  `MouseListener`, so deriving from `juce::MouseListener` as well made `this` ambiguous to
  convert and the build stopped. The press that moves the stop is a small `PressFocus` member
  that holds the editor by reference.
- **The editor is 166 KB, and `ProgramCheck` runs on a 1 MB stack.** A second editor on the
  frame, or the same one in a bare block, overflowed the stack and the program died before it
  printed a line. The check builds the editor on the heap and runs its body in a lambda, and
  `ProgramCheck` now sets stdout unbuffered, so a crash leaves the lines before it in the log.
- **`showPage()` focuses the page's button while the pages are built.** The constructor's first
  step from there landed one stop past the first, on `matrixPage` instead of `effectOn`. The
  constructor clears the pointer, then steps.

## What K4 found

Two things, both found by the check before it passed:

- **The routing cells were not stops.** `juce::Slider` refuses keyboard focus in its own
  constructor, and K1 gave the rotaries focus through `prepareControl()` only. The matrix cells
  are built by hand, so a page key on Alt+2 could reach the page's button and nothing else. Each
  cell now asks for focus where it is built.
- **JUCE's `findChildWithID()` reads one level of children.** A page's controls are children of
  the page, so the first version of the check found only the editor's own children and reported
  every page as "outside". The check walks the tree itself now.
- **A slider's value box was a stop.** It asks for the keyboard on its own, has no id, and is
  not the control a hand works, so Tab landed on one after each row of rotaries and the walk
  stopped there. `prepareControl()` turns focus off in each slider's children; a typed value
  reaches the box through the slider, which is where K6 puts it.

## What K5 found

Three things, each one a check that failed first:

- **A menu needs a window.** The first version opened a focused list with space, and
  `ProgramCheck` hung inside `showPopup()`: the menu is modal and waits for a press that a
  process with no window can never make. Nothing opens a menu in the editor now. The list
  keeps its own keys - the arrows and Return - and the check stays on the arrows, which pick
  an item without a menu. A player without a mouse steps a list rather than opening it,
  which is also the better reach for automation.
- **Space is the editor's key, not the button's.** `juce::Button` presses on Return alone, so
  Return needed no code; space did. It is taken only while the stop is on a button, so a host
  that hands space to the window keeps it everywhere else (K8).
- **A list's pick is a message.** `ComboBox::keyPressed()` sends its change rather than
  applying it, so the arrow's effect arrives after the loop turns. The check pumps between the
  key and the reading; a check that read the processor on the same line saw nothing move.

## What K6 found

Three things, each one a check that failed first:

- **A built key carries no character.** A key a window delivers carries the character it types;
  `juce::KeyPress('5')` carries the key code alone, and the first version of the editor read
  only the character, so the digit did nothing. The editor reads the key code when the
  character is absent, and the check builds its keys the way a window does.
- **Return and Escape post their message.** The box answers them on the message loop, not on
  the key, so a check that read the value on the same line saw nothing move.
- **A label with no focus commits at once.** `Label::textEditorTextChanged` commits when the
  label does not hold the keyboard focus, which is every label in a process with no window. So
  the box takes the typed number on the first turn of the loop, and a windowless check cannot
  tell Return from that commit, or reach Escape at all. The check pins the value the plan asks
  for; Return and Escape stay the box's own keys, and a window is where they are seen.

## What K7 found

Three things, each one a check that failed first:

- **A windowless process has no handler.** `Component::getAccessibilityHandler()` answers null
  without a window handle, so a check that asked the control for its handler got nothing. The
  check builds the handler with `createAccessibilityHandler()`, which is the call a window makes
  one step earlier, so the title and the description are the ones a screen reader would read.
- **`getTextFromValue()` is not const.** The description is built from the slider's own text, so
  the helper takes the slider by reference rather than by const reference.
- **The pass runs after the surface is built, not inside it.** The program list and the two
  register boxes are made by hand, outside the page code that names the others, so a pass that
  ran as each page was built missed them. It now runs once at the end, over every control, and
  the lists it names there are kept in step where their values move.
- **One helper writes a list's words, and only where the value moves.** The first cut built the
  words ten times a second to catch a change. Now each place that moves a list's item writes
  them, through one helper that skips a write that would repeat, so no timer carries a name and
  no two paths can say different words.
- **An item reaches a chooser by two paths.** A hand picks it through the list's own change,
  and a host writes it through the parameter attachment. The description is refreshed on both,
  because either path can move the item.
- **The sequencer page was half named.** Its eight steps go through `prepareControl` and its
  switch through the pass, but the step-division chooser had neither a title nor a description:
  the tooltip was there for a hand and nothing was there for a reader. Its label is its title
  now, and the division it is on is its description.
- **A cell had a title but no description.** The matrix bars were named "LFO 1 to LFO Depth",
  the same words on both panels, and said nothing about the value between -100 and 100. The
  title now ends in the end it belongs to, and the description carries the value and the range,
  from the bar's own change and from a routing the processor pushes.
- **`getText()` is empty when a list has no item.** The register box draws "No register" and
  `getText()` answers nothing, so the first cut told a reader "now nothing" over a box that
  says "No register". The words now come from the placeholder when no item is selected.
- **The value is the slider's, not the parameter's.** The description reads the slider, which
  the attachment keeps in step with the parameter, so a host lane and a restored project move
  it too. It is refreshed from the slider's own change, not from a timer.

## What K8 found

- **The refusals were in four places.** Each branch tested Ctrl and Command again, so the policy
  was the shape of the code rather than a rule. A key that carries Ctrl, Command or a function
  code is now refused once, at the top, and a branch below can only run for a key no host owns.
- **Alt was still a clause in three branches.** Alt is refused in the same place as Ctrl,
  Command and the function keys now, save for the five page digits, which is a block of its own
  above that refusal. No branch below tests a key a host owns, so a new branch cannot forget to.
- **Space is not a shortcut.** It presses a button that has the keys and is left to the host
  everywhere else, which is why the check presses it on a rotary and on a button with different
  hopes: refused on the rotary, taken on the button.
- **The keys are in the guide now.** `docs/User-Guide.md` has a Keyboard section with the table,
  so a player finds them without this file.

## What K9 found

- **The window has no spare height for a row.** The working area is 572 px and the Modern page
  fills all but 2 of them, so a 12 px line could not have a row of its own: it would take 2 px
  from a page. Two ways to find them were tried and rejected - trimming the pages, which moved
  the pair figure off the 16 px line its own check holds, and taking 2 px from the gap over the
  pages, which left one gap at 4 where its siblings are 6. The line is 10 px instead, which is
  its font's own height: the Modern page's bottom row ends at 748 and the line runs to the
  foot, from 750 to 760. The lowest control is at 678 on Classic, 556 on Routing, 748 on Modern
  and 348 on Sequencer. A check reads the one lowest bottom in the window against the line's
  top and fails under 2 px, which is how the flush first version was caught, and a second fact
  holds the line's height at its font's so a shorter line cannot clip the letters. The window
  stays at 768 (6.2).
- **A key that works is the key that hides it.** The line goes on the first key the editor
  takes, and on nothing else, so a player who never touches the keys keeps it until they do.
- **The tooltip is the way to the rest.** The line is short by design; the tooltip names the
  guide's Keyboard section, where every key is written down.

## Why the keys are these keys

| Key | Why not something else |
| --- | --- |
| Tab, Shift-Tab | Every desktop toolkit uses them, and JUCE's own traversal is replaced rather than added to, so the order is the window's and not the component tree's. |
| Arrows | A rotary's own step, the amount a hand expects. JUCE refuses arrows that carry a modifier, so Shift is free. |
| Shift+arrow | Ten steps, for a long parameter (a 30 s duration, a 1500 ms delay). |
| Page Up, Page Down | A tenth of the range, for the parameters with no useful step size. |
| Home, End | The ends, in one press. |
| Alt+1 to Alt+5 | A host does not use Alt with digits, and it leaves the plain digits for a value box. |
| Return, space | A press on the control under the keyboard. Return is JUCE's own button and list key; space is the editor's, and only while a button has the stop. |
| Digits, letters | A value typed into the box of the rotary under the keyboard. The box belongs to the slider, so the keys stay with the rotary and the box is not a stop. |
