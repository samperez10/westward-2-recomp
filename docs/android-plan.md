# Android layer plan (deferred until the host boots)

Priority order from the project owner: recompilation first, Android second.
This document exists so the Android work is designed once, not discovered late.

## What carries over from Westward 1

`reference/ww1/android/` is a working template:

- `GameSurfaceView` — EGL surface, render thread, resize, pause/resume
- `WwTouchControlsOverlay` — synthesized mouse/keyboard events into the guest
- `WwQuickMenuOverlay` — edge drawer (display mode, touch pad, mute, ESC, exit)
- `MainActivity` — IME bridging, back handling, persistence

The overlays are the part worth copying closely; they are the result of real
device feedback (dead zones, multi-touch, gesture conflicts).

## What is different for Westward II

Westward II is a **Torque RTS**, not a point-and-click adventure. That changes
the input design:

| Interaction | Default mapping |
|---|---|
| Left click | tap |
| Drag select (rubber band) | one-finger drag |
| Right click (move/attack order) | dedicated **R-CLK** button, or two-finger tap |
| Shift-click (add to selection) | **SHIFT** latch button |
| Edge scroll | left-thumb compass pad, independent of the cursor |
| Middle-drag pan | two-finger drag |

This is exactly the mapping Westward 1's overlay converged on for its own RTS
sections, so the touch layer can start from that code.

## IME

Torque text fields are Win32 edit controls. The Android keyboard must open on
focus and close on blur:

1. Hook the guest's focus changes (Westward 1 hooked `UIEditBox::SetFocus` and
   `~UIEditBox`) and raise a "keyboard requested" flag.
2. `MainActivity` observes the flag and calls
   `InputMethodManager.showSoftInput` / `hideSoftInputFromWindow`.
3. Pan the viewport when the IME shrinks the window so the focused field stays
   visible; use `WindowInsets` rather than a hardcoded offset.
4. Send `VK_BACK` on keyboard dismissal, not on every back press.

## Quick menu

Same shape as Westward 1: a right-edge `‹` drawer with

- display mode (FIT 4:3 / FILL)
- touch pad on/off
- audio mute
- menu / back (ESC)
- exit

Keep it a pure overlay driven by flags the runtime exposes; do not let Kotlin
inspect game state directly.

## Non-negotiables learned from Westward 1

- A stall watchdog (8 s) that surfaces a dialog with frame count and last
  import, never a silent freeze.
- `p->on_error` wired to a native dialog from build #1.
- No hardcoded pixel offsets; use insets and the guest's 800x600 surface.
