# mppm — Pikmin 2 native port plan

Goal: a native build of Pikmin 2 (USA `GPVE01` first, then PAL `GPVP01` and JP `GPVJ01`) for desktop (macOS, Windows, Linux) and later mobile (iOS, Android). It should be playable with a controller or with keyboard and mouse, and support local and online multiplayer.

Base: the [projectPiki/pikmin2](https://github.com/projectPiki/pikmin2) decompilation (100% matched code, CC0). The full upstream history is kept, with the `upstream` remote pointing to that repo.

## Ground rules

- **No game assets in git, ever.** The player supplies their own disc image (`.iso`/`.gcm`/`.rvz`). The port verifies it against a supported region (`GPVE01` today; see [Regions](#regions-m41)) and extracts it at first run. Disc images and extracted data are gitignored.
- **Keep the upstream diff small.** Port changes go behind `#if TARGET_PC`, or in a separate `port/` layer that replaces the Dolphin SDK. The original matching build (`configure.py` + ninja + MWCC) must keep working, so we can keep merging upstream.
- **Pikmin 2 only.** No Pikmin 1 content or modes; new modes and features build on Pikmin 2's own game.
- **Vanilla by default.** Anything that changes gameplay is opt-in, off in the Original preset, and a `Net::Synced` setting (SETTINGS.md 14) so the host's value is forced on every peer and recorded in replays. Presentation-only additions are `Local`.
- **Watch licenses.** Aurora, SDL3, Dawn and nod are permissive. Dolphin is GPL-2.0+: we can study it as a reference, but copying its code would make this project GPL. Default: clean reimplementation.

## Architecture

```
src/, include/          upstream decomp (game + JSystem + MSL), with minimal #if TARGET_PC patches
port/
  sdk/                  host versions of Dolphin SDK pieces: OS (threads, alarms, time, arena), DVD, CARD (saves -> files), AI/DSP shims
  audio/                software mixer that replaces the JAudio2 DSP ucode
  input/                SDL3 gamepad + keyboard/mouse -> PAD, plus mouse-pointer and gyro aiming, menu pointer
  net/                  lockstep netcode, lobby client
  assets/               disc extraction (nod) + load-time endian/pointer fixups
  mods/                 data-mod overlay (M5.2); later captain/model packs and content packages
  diag/                 crash handler and report writer
  main.cpp              host entry point, frame loop
extern/aurora           GX/VI/PAD over WebGPU (Dawn) + SDL3; Metal on Apple, Vulkan/D3D12 elsewhere
CMakeLists.txt          native build (the MWCC matching build stays as it is)
```

### Main technical problems

1. **Compiler/ABI differences (MWCC/PPC32 -> Clang/x86-64/arm64).** Handle inline `asm` (~25 files), paired-single math (PSMTX/PSVEC: switch to C versions), `__declspec(section)`, PPC intrinsics (`__fabs`, `__frsqrte`, `__cntlzw`), and MWCC-only C++ quirks.
2. **64-bit pointers.** Loaders relocate offsets into pointers in place inside 32-bit fields (J3D models, JKRArchive, J2D screens, JMessage BMG, particles). Each loader needs a host-side relocation step. Turn on `-Wpointer-to-int-cast` and `-Wshorten-64-to-32` to find the rest.
3. **Big-endian data.** Every binary resource format is big-endian. Byte-swap per format at load time, in the same pass as pointer relocation. JSystem is shared with other Nintendo GameCube decomps, so look for existing JSystem PC-port fixes we can reuse.
4. **Graphics.** Aurora provides the GX API that `J3D`/`J2D` call. Gaps to fill: GX features Pikmin 2 uses that Aurora doesn't cover yet, EFB copies (fog/blur/"pikmin light" effects), and widescreen/high-res.
5. **Audio.** JAudio2 does its synthesis on the DSP through custom ucode. Reimplement the DSP voice mixer (ADPCM decode, resampling, envelopes, reverb) in software behind the `JASDsp` interface.
6. **Determinism (for online play).** Build game code with `-ffp-contract=off` and no fast-math. Route math through the decomp's own MSL/JMath functions and tables instead of the host libm, so x86 and ARM produce bit-identical results.

## Milestones

| # | Milestone | Done when |
|---|-----------|-----------|
| M0 | Repo + plan | The repository holds the decomp and this plan ✅ |
| M1 | Host compile | CMake builds all of `src/` for macOS arm64 with SDK stubs, and it links. CI compile check runs on macOS (Linux experimental; Windows later) ✅ |
| M2 | Boots | Disc extraction works, archives and models load (endian + pointer fixups), Aurora renders the Nintendo logo and title screen |
| M3 | Playable single-player | Input, audio, saves (memory card -> file). Story is completable on macOS |
| M4 | Desktop parity + local MP | Frame rate option with interpolation, Windows/Linux builds, controller hotplug, keyboard/mouse with pointer aim, remapping, settings UI (ImGui), widescreen. Local 2P Challenge/Battle with two controllers or keyboard/mouse + controller. Also: controller presets with matched prompts, mouse in the game's own menus, crash reporter (see [Input and camera](#input-and-camera-additions-m4) and [Crash reporter](#crash-reporter-m4)) |
| M4.1 | Regions | PAL `GPVP01` verifies, extracts and plays through day 3 and a Challenge cave on desktop, with its language choice; JP `GPVJ01` follows the same path |
| M5 | Online 2P | Delay-based lockstep input sync for 2P Challenge/Battle, lobby with join codes, periodic desync checksum (every 30 ticks). Extended to 2+ players and new modes in [ONLINE_MULTIPLAYER.md](ONLINE_MULTIPLAYER.md) |
| M6 | Co-op story | New mode: Player 2 controls Louie in the story, reusing the 2P split-screen/camera code. Works locally and online |
| M7 | Mobile | iOS (Metal), then Android (Vulkan). Touch controls + controller support |
| P1–P3 | Post-launch tracks | Optional modern controls, replayability modes, creator tools. After M5/M6, independent of M7 (see [Post-launch tracks](#post-launch-tracks-after-m5m6)) |
| Stretch | | Rollback netcode (snapshot JKRHeap arenas + game globals), map and cave authoring tools. (HD texture packs shipped in the launcher, SETTINGS.md 3) |

### Frame rate option

Settings → Video → **Frame Rate** (`video.frameRate`): `Original` (default) / `Match Display` / `60` / `90` / `120` / `144` / `165` / `240` / `Unlimited`, next to the VSync toggle. A second key, `video.smoothMotion`, turns on in-between pictures for the game itself. Reference: `docs/launcher/SETTINGS.md` 3.

The game paces itself by video retrace: `System::setFrameRate(n)` waits `n` VI retraces per frame (gameplay uses 2, so 30 fps). It sets `mDeltaTime = n / 60`, but much of the logic counts frames instead of using that delta. Just speeding up the loop would make the game run fast, so instead:

- **Logic stays on a fixed tick.** Game logic advances at the original rate (30 Hz in gameplay, 60 in menus). The host's 59.94 Hz retrace timer (`port/sdk/os_thread.cpp`) is the accumulator: ticks are counted against its grid, never against presented frames. This also keeps lockstep netcode deterministic.
- **Rendering is decoupled.** A frame policy (`port/launcher/frame_policy.cpp`) turns the setting, VSync and the display's refresh rate into a present cap; a cap below the tick rate skips presents and never slows ticks. Between ticks the renderer draws extra pictures with interpolated transforms (Smooth Motion).
- **Rollout, three phases:**
  1. The limiter, present skipping, the setting, and the start-menu scene running at the chosen rate (it is port-owned and time-based). The field still shows 30.
  2. Smooth Motion for J3D models and the camera in field sections, as an Experimental row.
  3. Direct-draw 3D, particles and shadows; Smooth Motion becomes a normal row, default on, supported at 60 FPS (one in-between picture per tick at the half step). Rates above 60 are labelled Experimental. Cutscenes and the 2D HUD keep their original 30 pictures a second; interpolating them is later work.

### Default keyboard/mouse layout (M4)

The mouse moves the throw cursor directly, like pointer aiming, instead of emulating the stick. Shipped as Input → Mouse → **Pointer Aim** (`input.pointerAim`, off by default; SETTINGS.md 4).

| Action | Input |
|--------|-------|
| Move captain | WASD |
| Throw (A) | Left click |
| Whistle (B) | Right click (hold to grow) |
| Dismiss (X) | Space |
| Swap captain (Y) | Tab |
| Swarm (C-stick) | Middle mouse + drag, or arrow keys |
| Camera (L/R/Z) | Q, E, R |
| Pause / menu | Esc |
| Scroll wheel | Bindable; default camera zoom (R) |
| Game menus | Pointer hover selects, left click confirms, right click backs out |

### Input and camera additions (M4)

Everything here is input mapping or presentation (`Local`) unless marked. Inputs from the mouse, gyro or a free camera end up as pad state before `p2_net_exchange`, so replays and lockstep see them like any other input.

| Item | What | Notes |
|------|------|-------|
| Controller presets and prompts | Nintendo-style positional defaults, one-click layout presets, live input preview, prompts and glyphs that name the connected controller's real buttons | Shipped in PR #20 (controls overhaul); SETTINGS.md 4 and 8 |
| Mouse in the game's menus | Hover and click in Pikmin 2's own 2D screens (title, file select, pause, world map, results, Piklopedia, treasure hoard), not only the launcher. Scroll wheel scrolls lists | Per-screen hit boxes in `port/input/` from J2D pane bounds; hover moves the selection and click sends A, so menu logic is unchanged. `PC_ONLY` hooks only where a screen has no pane to hit |
| Scroll-wheel shortcuts | Wheel as a bindable input in the field: camera zoom by default, other actions by choice | A binding that only maps to an existing button stays `Local`. A new shortcut that changes what the captain does (for example cycling the Pikmin type to throw) is a modern-control toggle (P1) and `Net::Synced` |
| Gyro aiming | Optional motion aiming of the throw cursor on controllers with a gyro (Switch Pro, Joy-Con, DualShock 4 / DualSense, handheld PCs), through SDL3 sensors | Feeds the same cursor path as mouse pointer aim, so it inherits that path's net handling. Off by default; recentre button, sensitivity, ratchet while held |
| Free camera (opt-in) | Smooth orbit and zoom on the right stick or mouse, in place of the original discrete L/R/Z steps | The camera is in the tick (ONLINE_MULTIPLAYER.md 2.10 item 4) and the stick is camera-relative, so this is `Net::Synced` and its inputs go through the input seam. The C-stick swarm needs a new binding while it is on. Original camera stays the default |

### Crash reporter (M4)

`port/diag/` catches fatal signals and SEH exceptions, and the game's own panics (`JUTException`, `system.cpp` abort paths, the paths `tools.panicScreen` already touches).

- **Report:** version and build hash, graphics backend and adapter, OS and CPU, non-default settings, mods list and content hash, current section and tick, a stack trace, and the last log lines. Online sessions add the session id and the last checksum.
- **Privacy:** user paths become `~`, the account name and the disc path are removed, and nothing is uploaded. The report is a local file.
- **Next launch:** the launcher shows "mppm closed unexpectedly", with **Copy report** and **Open GitHub issue** (prefilled title and template; the body comes from the clipboard, since issue URLs are length-limited). With input recording on, the last input log can be attached for a repro.
- Crash handling stays outside game code except the existing abort sites, which are already `PC_ONLY`.

### Regions (M4.1)

The decomp builds `GPVP01` and `GPVJ01` too (`config/`). Region differences are compile-time (`VERSION_PAL`, `VERSION_JP`, about 770 sites), and the host build sets `VERSION_GPVE01=1` (`CMakeLists.txt`).

- **Build:** compile the game once per region with that region's define, as the decomp does, and keep the upstream `#if`s as they are. The launcher stays shared and starts the game build that matches the verified disc.
- **Disc check:** known hashes per region. Texture packs are already keyed by Game ID (`textures/<GameID>/`); saves, the save manager and the shader cache need the same.
- **PAL:** the language choice maps to the game's own language setting. Ticks stay on the 59.94 Hz retrace timer, so PAL plays at 60 Hz pacing; no 50 Hz mode.
- **Online and mods:** a different region is a different build, so `build_hash` already rejects cross-region sessions. Mod manifests declare the regions they support, since some file names differ by region (`pelletlist_us.szs` vs `pelletlist_pal.szs`).
- **Order:** PAL first (English text, so testing reuses the USA scripts), then JP.

### Online design (M5–M6)

- **Model:** deterministic lockstep. Peers exchange only controller input per gameplay tick (30 Hz, 33.4 ms). Each sender picks its own input delay of 1–8 ticks from its measured one-way delay, and each tick of delay buys 33 ms of network slack. Details in [ONLINE_MULTIPLAYER.md](ONLINE_MULTIPLAYER.md) §2.2 and §2.10.
- **Transport:** ENet over UDP with NAT hole punching (libjuice) and a TURN relay fallback, plus a small self-hostable lobby server, `mppm-server` (ONLINE_MULTIPLAYER.md §2.11).
- **Sync safety:** same build hash and RNG seed at session start, and a checksum of selected sim state every 30 ticks to detect desyncs (ONLINE_MULTIPLAYER.md §2.7).

## Post-launch tracks (after M5/M6)

Separate from core parity. Each track can start once its dependency lands, and each item is opt-in: the Original preset and a default config play exactly like the GameCube. Anything that changes the simulation is a `Net::Synced` setting or part of `SessionConfig`, so it works in online co-op and VS, and replays re-verify headless.

### P1: Optional modern controls (after M5.1b's settings lock)

A "Modern controls" group in Settings > Gameplay, each a separate toggle, all off by default:

- **Swarm to cursor:** hold a button and the group runs to the throw cursor, pointer style. Shipped as **Swarm to Cursor** (`game.swarmToCursor`).
- **Lock-on and charge:** lock the cursor on a target, then send the group at it. Shipped as **Lock-On and Charge** (`game.lockOn`).
- **Blues only in water:** non-Blue Pikmin are not thrown into water, and they stay out of it while following. Shipped as **Blues Only in Water** (`game.bluesOnlyInWater`).
- **Fast pluck:** the plucking speed-up from the backlog. Shipped as Gameplay → Modern Controls → **Fast Pluck** (`game.fastPluck`, SETTINGS.md 6).
- **Pikmin AI polish:** task chaining (idle Pikmin pick up the next nearby job of the same kind; shipped as **Task Chaining**, `game.taskChaining`) and pathfinding fixes for known snags.

Each is a `PC_ONLY` branch on a `gP2Config` flag, so the matching build is unaffected.

### P2: Replayability and built-in modes

| Item | What | Builds on |
|------|------|-----------|
| Randomizer | Shuffles treasures, enemies, bosses and cave layouts from a short shareable seed code. A logic pass keeps every seed beatable (required upgrades and debt). Online co-op and VS randomizer races | Generated as a data-mod overlay (`port/mods/`), so the seed and options fold into `content_hash`; per-floor seeding as in ONLINE_MULTIPLAYER.md 2.3 |
| Difficulty and rule modifiers | Hard mode (enemy health and damage), Permadeath (a downed captain ends the file), custom rulesets such as Eternal Night | The M5.4 mutator system; `enemyParms.szs` overrides; synced through `SessionConfig` |
| Speedrun mode | In-game timer counted in sim ticks, splits on game events (treasure, debt milestones, area unlocks), personal bests, an optional LiveSplit connection. Runs can be verified from their input log | Replay and input-log infrastructure (M5.1a), headless runner. Port times are their own category, since loads differ from console |
| Achievements | Optional in-game list with unlock pop-ups, stored per profile, never fed back into the game | Game event hooks (as for post-match stats, ONLINE_MULTIPLAYER.md 6); RmlUi overlay. `Local` |

### P3: Creator and modding ecosystem (after M5.2)

- **Custom captains and model packs:** a mod kind for captain and Pikmin models with tints, voice banks and HUD icons, and a captain selector in the launcher (per player online). Cosmetic, so `Local`: collision and parms stay the game's, and peers without the pack see the default model.
- **Content packaging:** import and export of VS arenas, Challenge levels and co-op campaigns as one package file in the Mods window (drag and drop). Packages hold new and changed files only, never disc assets; the validators flag files identical to the disc.
- **Authoring (stretch):** cave unit and caveinfo editing and arena layout, starting from the formats documented for 7a.

## Immediate next steps

M1 is done. See [PORT_STATUS.md](PORT_STATUS.md) for the M2 work list.

### Original M1 steps (done)

1. Add `extern/aurora` (submodule) and a top-level `CMakeLists.txt` that compiles `src/` with Clang and `TARGET_PC=1`.
2. Write `port/sdk` stubs until the build links: the OS arena backed by `malloc`, DVD backed by the host filesystem.
3. Add the extraction tool (nod-rs `nodtool`, or nod linked in directly), with a SHA-1 check against the known `GPVE01` hash in `sha1/`.
4. Iterate on compile errors module by module: `Dolphin` -> `JSystem` -> `sysCommonU`/`sysGCU` -> `plugProject*`.

## Fidelity notes

Places where the host build is knowingly not bit-exact with the GameCube. Revisit when polishing.

- **`frsqrte`/`fres` estimates.** The hardware gives about 12-bit estimates, which the game's approximate `sqrtf` (`include/sqrt.h`) and `dolsqrtf` refine. Host builds use exact IEEE results. They stay deterministic across platforms (what netplay needs), but distances differ from the original by tiny amounts. If that ever visibly matters, emulate the documented hardware estimate tables.

- **`RETURN_GARBAGE(v)`.** A few original functions `return;` without a value, and MWCC returns whatever is in `r3`. Host builds return `v` (0/false). Check these against the disassembly if any of them behaves oddly.

## Open questions

- ~~Frame rate~~: decided. Original by default, with a Frame rate option up to uncapped (see above).
- ~~Lobby/relay server~~: decided. `mppm-server` on Fly.io for the lobby, Cloudflare Realtime TURN as the relay, self-hostable with Docker and a custom server URL (see [ONLINE_MULTIPLAYER.md](ONLINE_MULTIPLAYER.md) §2.11).
- Mobile distribution: personal sideload/TestFlight only? App stores are not realistic for this project.
- Region builds: separate executables, or one launcher loading a per-region game library? Either keeps the decomp's compile-time `#if`s.
- ~~Settings placement for P1 and gyro/free camera~~: decided. Keys reserved in SETTINGS.md 4 (`input.menuPointer`, `input.gyroAim`) and 6 (Modern Controls group, Synced, never in a preset).
