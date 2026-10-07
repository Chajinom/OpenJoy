# JIT Entitlement — Apple Managed Capability Request

Context for the managed capability request submitted to Apple Developer Support
(case #102981760180). Apple's response directed us to:
https://developer.apple.com/help/account/capabilities/capability-requests/

## What we are requesting

Permission to use JIT-related capabilities on **distribution (App Store) builds**:

- `com.apple.security.get-task-allow` (debugger attach) on iOS 26+
- The dynamic code signing / JIT memory capability (`MAP_JIT` executable pages)
  required by JIT-compiling emulator cores
- On iOS 17.4+ devices using the Trusted Execution / TXM model, the ability for
  the app to host its own debugserver attach through a loopback tunnel
  (the mechanism StikDebug / SideJITServer use today over the developer tunnel)

## Request text (paste into the capability request form)

```
App name:        OpenJoy
Bundle ID:       com.chajinom.openjoy
Capability:      JIT compilation / debugger attach (get-task-allow,
                 dynamic code signing) for distribution builds

Use case:

OpenJoy is a multi-system retro game console emulator (Nintendo DS, 3DS,
PlayStation, Game Boy, and similar platforms). Emulator cores emulate a
guest CPU on the host ARM processor. For the more demanding systems —
Nintendo 3DS, GameCube/Wii-class, and modern handhelds — interpretation is
orders of magnitude too slow for real-time gameplay on iPhone and iPad
hardware. Dynamic recompilation (JIT) is the only viable execution model:
guest ARM/RISC code is translated once into native code and executed in
place, reducing CPU usage by roughly 60% versus interpretation in our
measurements. This directly translates into battery life and sustained
performance — the difference between a playable product and a slideshow.

Security model:

The JIT we request is entirely process-internal: the emulator allocates
JIT regions for its own translated code and never executes code outside
its own sandbox, never modifies other processes, and never exposes the
capability to user input. All translated code originates from the app's
own bundled cores operating on user-supplied game data — the same model
web browsers use for JavaScript JIT (which is already permitted via the
com.apple.developer.web-browser entitlement family).

Current workaround and its cost:

Today the only way to achieve JIT on iOS outside Xcode debugging is to
self-attach a debugserver over the developer tunnel (RSD) using a pairing
file generated on a desktop computer. This requires every user to own a
Mac/PC, keep a pairing file alive, and re-establish the tunnel over
Wi-Fi — a process with a high failure rate that is effectively impossible
for non-technical users. We are not asking to weaken platform security;
we are asking for a supported path to use the same JIT execution model
that is already technically possible on the device, under an Apple-
granted managed capability.

Precedent:

Alternative marketplace distribution in the EU already permits JIT for
emulators (e.g., AltStore PAL). Major emulators such as PojavLauncher
and UTM have publicly documented that App Store submission is blocked
solely by the absence of a JIT entitlement — UTM had to ship a severely
degraded "UTM SE" interpreter build. Granting this capability for
distribution would let a compliant, reviewed App Store build deliver the
same performance that sideloading already achieves, without pushing
users toward unsigned distribution channels.

What we ask:

Either (a) approval of JIT/debug-attach entitlements for our App Store
distribution profile, or (b) a definitive statement of which entitlement
name and process Apple requires for JIT on iOS App Store builds, so we
can evaluate feasibility and plan accordingly.
```

## Why this matters for OpenJoy

- JIT cuts emulated-CPU cost ~60%: less heat, ~10× longer playable battery time.
- Without it, 3DS-class cores cannot hit full speed on current hardware.
- The sideload-only StikJIT path (pairing file + VPN tunnel) works today but
  cannot ship on the App Store — this request is the App Store path.

## If Apple denies

Plan B stays in place: keep the pairing-file + `OpenJoyTunnel` JIT flow for
sideload builds, and ship the App Store build with JIT cores disabled
(interpreted cores only). That decision is documented in
`OPENJOY_CONTEXT.md`.
