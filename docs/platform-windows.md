# Windows

Written for 64-bit Windows 10 and 11. Build and install instructions are in the [README](../README.md#install).

## Service and agent

```mermaid
flowchart LR
    SCM[Service Control Manager] --> S["keyboard-desktop-switch service<br/>(LocalSystem, Session 0)"]
    S -- "CreateProcessAsUser<br/>(user's token)" --> A1["agent in session 1<br/>WH_KEYBOARD_LL hook"]
    S -- "one per logged-on session" --> A2["agent in session 2"]
```

A Windows service runs in Session 0, which has no access to the user's desktop. A keyboard hook
installed there would never see any typing. The work is therefore split:

* The **service** starts at boot and never touches keyboard input. It starts one agent in every session
  with a logged-on user, at service start and on logon, unlock, and console or remote connect. It
  restarts an agent that fails, first after 1 s and then with growing delays up to 60 s.
* The **agent** (`windows-agent`) runs in the user's session with the user's normal rights. It owns the
  hook and does the remapping. Only one agent can run per session.

`keyboard-desktop-switch install` registers the service with automatic start. Windows restarts it after
a failure: after 5 s for the first two within a day, then after 30 s.

When the service stops, the agents release every injected key, remove their hook and exit. An agent also
exits if the service process dies, so an old agent never runs next to a new service.

`keyboard-desktop-switch run` runs the same code in the foreground, without the service. Stop the
service first.

## Files

| What | Where | Who can write |
|---|---|---|
| Program | `%ProgramFiles%\keyboard-desktop-switch\keyboard-desktop-switch.exe` | administrators |
| Service log | `%ProgramData%\keyboard-desktop-switch\logs\service.log` | SYSTEM and administrators; users can read |
| Agent log | `%LOCALAPPDATA%\keyboard-desktop-switch\agent.log` | the user |

The service runs as LocalSystem, so nobody but an administrator may be able to replace its program.
`install` refuses to register a binary outside `%ProgramFiles%`.

`%ProgramData%` lets every user create folders. `install` therefore gives the
`keyboard-desktop-switch` folder there an explicit ACL that inherits nothing: SYSTEM and Administrators
have full control, Users can read. It refuses to use a folder that belongs to somebody else, or that
contains a file or link of somebody else.

A log that exceeds 1 MiB is renamed to `.log.1`, replacing the previous one. Logs never contain
keystrokes or key names.

## Permissions

* `install`, `uninstall`, `start`, `stop`, `restart` and `reload` need an elevated terminal. `status`
  and `config` do not.
* The remapping itself needs no special right. Any desktop program may install a low-level keyboard
  hook.

## Event handling

* The hook is `SetWindowsHookExW(WH_KEYBOARD_LL)` on a thread that pumps messages.
* A key is identified by scan code and extended bit. That separates left from right modifiers and does
  not depend on the keyboard layout.
* Injected input passes untouched, both this program's own and that of other software. So do events the
  keyboard driver makes up, such as the extra Control of AltGr.
* Windows does not mark auto-repeat in low-level hooks. The engine recognises a repeat as another press
  of a key that is already down.
* `SendInput` is called while the hook procedure runs. If Windows does not accept the input, the original
  key passes unmapped. See [architecture.md](architecture.md#when-injection-fails).
* Windows skips a hook that answers too slowly, and removes it without notice if that happens too often.
  Key events during a lock screen, a UAC prompt or sleep never reach the agent. The agent therefore
  releases all injected keys and reinstalls its hook after each of these, and on `reload`.
* When an agent starts, it releases Ctrl, Alt and left Win keys that are logically down. An agent that was
  killed may have left them behind.

## Limitations

* **Elevated windows.** While a window that runs as administrator has the focus, Windows does not call the
  hook of a normal process. The keyboard is unmapped there. See
  [elevated-agent mode](#elevated-agent-mode).
* **A modifier released in an elevated window.** If you press physical Ctrl in a normal window and release
  it while an elevated one has the focus, the agent does not see the release. The injected Alt stays
  down until you press and release that key again in a normal window. Alt and Ctrl on the other side
  behave the same way.
* **Secure desktop.** UAC prompts, the lock screen and Ctrl+Alt+Del run on a desktop of their own. No
  setting of this program covers them.
* **Mouse clicks after a switch.** After a desktop switch with physical Ctrl still held, Alt is pressed
  again only by the next key. A mouse click before that is a plain click, not Alt + click.
* **Several hooks.** Windows calls the most recently installed keyboard hook first. Another remapper, such
  as AutoHotkey, sees either the physical keys or nothing of a remapped one, depending on the order.
* **keyboard-chatter-filter** can run at the same time in either order. If this program's hook comes first,
  the filter does not see F2 and the arrow of a desktop switch, so it cannot remove chatter there. A
  bouncing arrow key may then switch twice.
* **Blocked injection is not always reported.** `SendInput` does not say when User Interface Privilege
  Isolation (the rule that protects elevated windows) dropped the input. The agent then takes it for
  delivered, and *Injection failures* in `status` does not count it.

## Elevated-agent mode

`kElevatedAgent` in `include/desktop_switch/keymap.h` is a compile-time switch, `false` by default. With
`true`, the service starts the agent with the administrator token of the logged-on user, so the remaps
also work in elevated windows. It has no effect for users who are not administrators. UAC prompts and the
lock screen stay out of reach.

The price is a permanently running administrator process in the user's session:

* It handles all keyboard input with administrator rights, so a bug in it has them too.
* It writes its log to `%LOCALAPPDATA%`, a folder that programs without administrator rights can change.
  Such a program could try to redirect the log to a protected place.

Leave it off unless the unmapped keyboard in elevated windows really bothers you. With it on, `status` in a
normal terminal may not show the counters; use an elevated one.

## PowerToys

PowerToys Keyboard Manager must not apply the same rules at the same time: Ctrl and Alt would be swapped
twice. Switch it off in PowerToys Settings > Keyboard Manager, or delete the Ctrl/Alt remaps, the F2 remap
and the four arrow shortcuts there. The rest of PowerToys is not affected.

`install.ps1` checks `%LOCALAPPDATA%\Microsoft\PowerToys\Keyboard Manager\default.json` when the Keyboard
Manager process is running, and stops if it finds one of these rules. It only warns if it cannot read the
file. It checks once, at installation: turning Keyboard Manager back on later is not detected.

If you elevate with a different account, the script looks at the settings of that account and will not find
yours.

## Manual verification checklist

The unit tests cover the remap logic, not the hook, the service or the scripts. Go through this list after
the first installation and after changes in `src/windows/`. "Ctrl" and "Alt" are the physical keys.

1. PowerToys Keyboard Manager is off. `install.ps1` finishes without an error.
2. `keyboard-desktop-switch status` shows the service running, the agent running and the hook active.
3. Type normally in Notepad. Capitals, held keys and repeats work.
4. Alt+C and Alt+V copy and paste. Ctrl+F4 closes a window. Try the left and the right keys.
5. With at least three virtual desktops, left Ctrl + Right and left Ctrl + Left switch in both
   directions. The same with right Ctrl. Holding the arrow switches once.
6. F2 opens Task View.
7. After a switch, release all keys. No menu bar is activated and the Start menu stays closed. Type a few
   letters: none of them acts as a shortcut, so no modifier is stuck.
8. Switch desktops, keep Ctrl held and press Tab. The Alt+Tab window list appears.
9. Lock with Win+L and unlock. Repeat steps 4 and 5.
10. Let the computer sleep and wake it. Repeat steps 4 and 5.
11. Restart the computer. After logon, `status` shows the agent running without any action.
12. End the agent in Task Manager (the `keyboard-desktop-switch` process that runs as you). The keyboard
    is unmapped at once, a new agent starts about a second later, and no key is stuck.
13. Focus an elevated window: the keyboard is unmapped there, and mapped again in the next normal window.
14. `scripts\uninstall.ps1` in an elevated PowerShell. Ctrl, Alt, F2 and Ctrl + arrow act as on any
    other keyboard. The service is gone from `services.msc`.
