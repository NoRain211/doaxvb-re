# Native controller controls

The Windows host reads up to four gamepads through SDL3 into the game's four
controller ports. A newly connected gamepad takes the lowest free port and
keeps it until it disconnects. The keyboard drives the selected player port
(`P1`–`P4`, defaulting to `P1`; configurable in the launcher's Game page, via
`RECOMP_KEYBOARD_PORT=0..3`, or with `--keyboard-port 0..3`). Keyboard bindings
are stored in `private/keyboard.json` (`RECOMP_KEYBOARD_SETTINGS`) and can be
viewed or rebound from the launcher's Key bindings dialog. Xbox Series
controller menu navigation and scored Exhibition play have been observed.
Physical two-controller play remains unproven.

PlayStation 4 and 5 controllers use SDL's positional mapping
(Cross/Circle/Square/Triangle as A/B/X/Y, L1/R1 as Black/White, Options as
Start, Share/Create as Back). Only a virtual-gamepad check covers them so far,
not physical hardware or a USB/Bluetooth transport. Set `RECOMP_INPUT_TRACE=1`
to log each gamepad's name, port, changed port-0 samples and vibration.

Do not run DS4Windows while playing. It adds an emulated Xbox controller
alongside the real one, so one physical pad takes two ports. Connect the
PlayStation controller directly instead. Steam Input does the same when the
game is launched through Steam; turn it off for the game.

The original game contains separate digital and analog control modes, including
button assignments. The current candidate starts in Digital, including when
loading an older Analog save. An explicit later choice in Controller Settings
is remembered as a PC preference. A manual restart restored an explicit Analog
choice, followed by the player selecting and storing Digital. Use its digital mode for a physical
controller: the host's face buttons report released or fully pressed, while
triggers retain their
analog values. The original digital volleyball defaults are:

| Xbox button | Action |
|---|---|
| A | Strong attack |
| X | Soft attack |
| B | Strong receive |
| Y | Soft receive |

The pool-jump input path reuses the digital strength choice: with these default
bindings, A/B select a long jump (two pads), and X/Y select a short jump (one
pad). These mappings pass isolated checks of the current compiled game code;
natural short/long jumps in the minigame still need manual verification.

These are existing game bindings, not newly added host remapping. The traced
volleyball pressure path selects soft or strong using a calibrated threshold.
The downstream action checks use that category, not a pressure gradient within
soft or strong. An exhaustive isolated check of all 256 pressure values, both
action channels and three thresholds passes (1,536 cases). This establishes the
traced input decision, not identical shot outcomes across different timing or
game states. No distinct medium tier has been found. Button configuration can
change the defaults above.

The runtime input model and adapter preserve all eight pressure bytes. The
current Windows SDL3 backend does not expose analog face-button pressure;
support for a pressure-capable device requires a backend that supplies it.

Scripted game input has selected Digital Control, exited the controller menu,
and reopened it with the setting retained and the soft/strong labels visible.
In a running Exhibition match, scripted full-pressure face-button inputs also
produced the distinct strong masks for A/B and soft masks for X/Y. Actual shot
outcomes and physical-controller strength selection still need verification.
Earlier candidates restored an existing vacation save's Analog setting; the
current candidate applies the separate explicit PC preference after loading.

Scripted input also opened Analog calibration from a paused Exhibition match
and returned to visible active play twice without crashing (#31 complete).
The native Digital configuration prototype is accepted (#10 complete).
Physical shot outcomes and pool-jump verification remain under offline
acceptance #16; the prototype does not establish complete controller support.

Manual sessions use physical host input without scripted pulses. Keyboard
bindings apply only while the game process owns the foreground window. A
reported hands-off menu back-out remains under investigation; this focus guard
is not established as its cause or complete fix.

## Vibration

The game's rumble reaches the gamepad on the same port. It stops when the game
exits normally, or within one second if the game stops sending it.

The save stores the Vibration setting. Saves from earlier builds load with it
off: the retail default is off, and earlier builds also reported controllers
without motors, which makes Controller Settings turn it off. Turn Vibration on
once in Controller Settings. The runner defaults it to on for new options.
