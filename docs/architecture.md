# Architecture

One C++20 executable. A platform-independent core decides what each key event becomes. A thin Windows
layer feeds it events from a low-level keyboard hook and injects what it asks for.

## Layers

| Layer | Location | Depends on |
|---|---|---|
| Core: the remap table and `RemapEngine` | `include/desktop_switch/`, `src/core/` | C++ standard library |
| Translation between Windows key events and the core types, pure functions | `src/windows/key_mapping.*` | core |
| Logging, command line, status text | `src/common/` | core |
| Hook, output, agent, service, command implementations | `src/windows/` | all of the above and Win32 |
| Entry point | `src/app/main.cpp`, `src/app/platform.h` | all of the above |

The core includes no Windows header, and its tests link only against it. Three interfaces in
`include/desktop_switch/keyboard_io.h` connect the layers:

* `IKeyboardInterceptor`: the source of physical key events. `WinKeyboardInterceptor` owns the
  `WH_KEYBOARD_LL` hook and removes it in `stop()` and in its destructor.
* `IKeyEventHandler`: receives one event and answers `Pass` or `Suppress`. `RemapEngine` implements it.
* `IKeyboardOutput`: injects a batch of strokes and returns how many were accepted.
  `WinKeyboardOutput` calls `SendInput`.

The table in `src/core/keymap.cpp` has two parts: single keys and chords. A chord is a physical
modifier plus an action key.

## The path of one event

1. A key moves. Windows calls the hook procedure in the agent before any application sees the event.
2. `to_key_event` drops everything that is not a physical key: the program's own injected events
   (marked in `dwExtraInfo`), all other injected input, and companions that the keyboard driver makes
   up, such as the extra Control of AltGr. These pass untouched.
3. `RemapEngine::on_key_event` builds one batch of strokes for the event, sends it through
   `IKeyboardOutput::emit`, and answers `Pass` or `Suppress`.
4. The hook procedure swallows a suppressed event and hands on a passed one.

A physical key is identified by its scan code and extended bit, so left and right modifiers are
separate and the keyboard layout does not matter. The table itself uses virtual-key codes.

### Why SendInput is called inside the hook

The engine needs the result of the injection before the hook procedure returns, because it swallows
the original event only if its replacement was accepted. Queuing the injection for later would mean
deciding blind, and a blocked injection would lose the key.

The cost is re-entrancy. `SendInput` runs the hooks for each injected event before it returns, so the
hook procedure is entered again while the engine is still working. Those nested calls end in step 2
and never reach the engine.

## Physical state and a single hook

Every decision is based on which *physical* keys are held. The engine never asks Windows for the
modifier state, because that already contains the results of its own remaps.

The chords are therefore written with the physical modifier. PowerToys lists them with the modifier
after the swap (`164;37`, Left Alt + Left Arrow, for physical Left Ctrl + Left Arrow). Matching
physical keys gives the same behaviour and removes the dependency between the two kinds of rule. For
the same reason one hook handles both: with two, the result would depend on which one Windows calls
first.

## What a held key does

The engine remembers for each physical key what its key-down did, so that repeats and the key-up
follow it:

| Mode | Meaning | Repeat | Key-up |
|---|---|---|---|
| `Native` | not in the table | passes | passes |
| `Remap` | holds its targets | sent again for a single target; nothing for a combination such as Win + Tab | releases the targets |
| `Parked` | a remapped modifier whose target is released because of a chord | nothing | nothing left to release |
| `Chord` | holds the targets of a chord | nothing, so holding the arrow switches one desktop | releases the targets |
| `Consumed` | its chord ended while the key was still held | nothing | nothing |

### Reference counts

Two physical keys can hold the same target. Physical Left Alt and the Left Ctrl + arrow chord both
hold Left Ctrl, for example. The engine counts the holders of each target. The target goes down with
the first one and up with the last one, so releasing one key does not take the target away from the
other.

## The chord sequence

Physical Left Ctrl, then Left Arrow, then both released:

| Physical event | Injected |
|---|---|
| Left Ctrl down | Alt down |
| Left Arrow down | **Ctrl down, Alt up**, Win down, Left down |
| Left Arrow up | Left up, Win up, Ctrl up |
| Left Ctrl up | nothing |

Holding physical Ctrl has already pressed Alt, before anyone could know that an arrow would follow.
Alt has to go, or Windows would see Win + Ctrl + Alt + Left. The order matters:

* Ctrl goes down before Alt goes up. An Alt that is pressed and released with nothing in between
  activates the menu bar of the focused window. With Ctrl in between it is not a lone Alt press.
* Win goes down after Alt has gone up, so the two never overlap.

That is why the chords in `keymap.cpp` start with Ctrl, although PowerToys writes Win first. The first
target covers the release of the modifier; the others follow it.

A chord ends when the arrow is released, when its modifier is released, or when a key other than an
arrow is pressed.

### Parking

After a switch, physical Ctrl may still be held while its Alt is already released. The key is
*parked*. Another arrow starts the next chord directly. Any other key first presses Alt again, so that
Ctrl + Tab on the physical keys still arrives as Alt + Tab. That key is then re-injected behind the
Alt instead of passed, because a passed event would overtake it.

A mouse click does not un-park, since the program has no mouse hook.

## When injection fails

Windows can refuse injected input, for example while the secure desktop is shown. The engine then
fails open: the original event passes, and the key behaves as if it were not in the table until it is
released. The keyboard stays usable, only unmapped.

A batch can also be delivered in part. The engine therefore keeps two records: what should be down
(the reference counts) and what Windows accepted as down. A target that is down but no longer wanted is
an *owed release*. Owed releases go out at the front of the next batch, whatever key causes it, until
they succeed. `status` counts failed batches, and the output adapter logs the first failure and then
every hundredth.

`RemapEngine::reset()` releases everything that is down and forgets all state. The agent calls it when
events may have been missed: hook stop, `reload`, unlock, resume from sleep and the return from a UAC prompt.

## Tests

* `tests/remap_engine_tests.cpp`: the engine and the table, through a fake output.
* `tests/adapter_logic_tests.cpp`: translation of Windows key events.
* `tests/common_tests.cpp`: command line, status text, logging.

The hook, the agent, the service and the scripts need a real desktop. They are covered by the
[manual checklist](platform-windows.md#manual-verification-checklist).
