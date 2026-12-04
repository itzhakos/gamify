# Steam Link / Remote Play from the Wine Steam

State on 2026-12-02 (Mac Studio M4 Max, macOS 27.2, installed Gamify 0.16, bottle `Steam`, God of
War Ragnarök, iPhone as the Steam Link client). Three runtime patches are written and tested but not
released: they are in the shared source tree, in `build/steam-root` (a copy of the 0.16 app runtime
plus the four changed files) and in `runtimes/winecx-full-loopback`; `runtimes/winecx-full` itself
has not been rebuilt. The user's installed 0.16 app has had the four files since 2026-12-02 08:38
(copied by hand, see "Open"); winecoreaudio.so was replaced again at 21:09 and 21:25 the same day
with the two fixes found in the evening (rows 5 and 6 below), and winemac.so at 22:42 with the
screen read (row 7, `winemac-screen-read.patch`).

## What was broken, and why

| Symptom | Cause | Fix |
|---|---|---|
| The client stays on its loading spinner, for every stream | Steam's hardware encoder stages ask the Steam Client Service to raise the GPU scheduling class. `SteamService.dll` imports `gdi32!D3DKMTSetProcessSchedulingPriorityClass` by name; Wine has no such export, the import is a stub that raises, the service dies and the encoder thread waits for its answer | `gdi32-d3dkmt-scheduling-priority.patch` |
| The game freezes with a white window when the stream (or a recording) reaches it | The overlay's D3D12 capture asks for an NV12 texture; D3DMetal builds an `MTLTextureDescriptor` with an invalid pixel format, Metal aborts, Streamline's crash handler hangs in `MiniDumpWriteDump` | `ntdll-d3dmetal-yuv-guard.patch` (or `src/yuvguard` injected) |
| No sound on the client | Steam records "system audio" with WASAPI loopback; winecoreaudio had no `get_loopback_capture_device` | `winecoreaudio-loopback.patch` |
| 25-35 ms between frames, smeared picture | libx264 with 2 threads: Steam sizes its encoder from the CPUs it sees and the bottle has `cpus = 3` | `SoftwareEncodingThreadCount` in Steam's settings (8 in the user's bottle) |
| No sound on the client although `Recording system audio` succeeds, from the Mac's 26th hour of uptime | winecoreaudio stamped capture packets with `stamp * 10000000 / freq`: past INT64 after 25.6 h of uptime, negative for every other 25.6 h after that. Steam takes the stamp as unsigned and drops every sample (`drop_after`) | `winecoreaudio-loopback.patch` (`qpc_now_100ns`, exact packet times) |
| Black picture on the client until a game is running: nothing of Steam itself to see | Steam's desktop capture is a BitBlt from the screen DC. Such a DC has no window surface, the Mac driver had no `pGetImage`, the read failed | `winemac-screen-read.patch`: window surfaces in shared memory, the screen composed from them |
| The game offers nothing above 1024x768 and the stream is a 4:3 1024x768 picture, after a Screen Sharing session to the Mac | The session swaps the Mac's display for a virtual one and back, the display IDs change, and win32u could not point its source index link at the new display: every program saw the fallback monitor, 1024x768 with no modes | `win32u-display-source-link.patch`; `dispmodes.exe repair` for a bottle that is already running |
| No sound on the client (an iPad) after the user's AirPods had been connected to the Mac; `Audio recording init failed, couldn't get mix format: 0x80004005` | Steam had the AirPods as its default render endpoint from its start; they then moved to the iPad. `GetMixFormat` on an endpoint whose device CoreAudio no longer has failed, and Steam gave up on system audio for that stream and every later one. Without the loopback stream there is no keep-alive either: encode back at 35-70 ms | `winecoreaudio-loopback.patch`: such an endpoint gets the bus's format; the keep-alive uses the default output unit |
| 30-50 ms to encode a frame, 40 fps, while the game is frontmost and full screen | macOS Game Mode: launchservicesd moves every other app to its `gameconsole` roles, where a non-focal app gets the background role (E-cores, lowest priority). Steam, which encodes and sends the stream, is such an app | `winecoreaudio-loopback.patch` (a silent output unit next to the loopback stream: CoreAudio's AudioHAL assertion keeps the non-focal role) |

Until the gdi32 patch is installed, "Enable hardware encoding" off (Steam > Settings > Remote Play >
Enable Advanced Host Options) avoids the first row: `streaming_v2` in
`userdata/<id>/config/localconfig.vdf`, `"ServerConfigEnabled" "1"`, `"EnableHardwareEncoding" "0"`.
It only covers streaming: Game Recording still tries the hardware stages.

## How each cause was found

- **Spinner.** `logs/streaming_log.txt` stopped at `Trying to create an encoder for streaming:
  [hardware_enabled=true]` with neither `Created encoder` nor `Failed to create an encoder`, later
  `Abandoning stuck video encoder`. A winedbg `bt all` of steam.exe put the `CGameStreamVideoEncoder`
  thread in SteamUI.dll's hardware search (RVA 0x1aad50: Pyrowave, NVENC, AMF, MFX), inside
  `IClientInstallUtils::SetProcessSchedulingPriorityClass(pid, raise, 2)`. `SteamService.dll` (32-bit)
  has the string `SteamService: D3DKMTSetProcessSchedulingPriorityClass failed with status=%d!` and
  the function in its import table; `dlls/gdi32/gdi32.spec` has no such line and win32u only `@ stub`.
  The service log showed `Startup` after `Startup` with no `Shutdown`. With the export:
  `Trying to create an encoder for recording: [hardware_enabled=true]` then, 20 ms later,
  `Created encoder X264 for codec 4`. Attaching winedbg to steam.exe made Steam restart itself once.
- **Freeze.** With the game started first and the phone connected afterwards, the game froze at the
  overlay's `initializing native D3D12 capture`. SuspendThread and winedbg hang on GoWR (one thread
  never stops), so the stacks were read without suspending: the PE registers Wine saves at syscall
  entry (`TEB+0x328` = `amd64_thread_data()->syscall_frame`, rip at +0x70, rsp +0x88, rbp +0x98) fed
  to dbghelp's StackWalk64. DxRenderThread was in `MiniDumpWriteDump` called from `sl.interposer`'s
  exception handler, dispatched from `pthread_kill`; Steam's launch log had Metal's `failed assertion
  ... MTLTextureDescriptor has invalid pixelFormat (0)`. gameoverlayrenderer64 at 0x180075f9e asks
  for format 103 (NV12) through `CreateCommittedResource` and, when that fails, logs `no renderable
  NV12 surface, leaving the YUV conversion to the CPU`. D3DMetal ships C++ symbols:
  `D3D12Device::validateTextureDescriptor` accepts NV12 and `D3DMTexture::CreateTexture` never checks
  what Metal returned. `MTL_ERROR_MODE=nslog` (Metal: ignore, assert, nslog, oslog, exception) stops
  the abort but the creation then "succeeds" with a broken texture: `timed out waiting on capture
  fence, disabling capture` and a frozen game later.
- **Sound.** `Audio recording init failed, couldn't initialize the audio client loopback:
  0x80004001`: mmdevapi calls the backend's `get_loopback_capture_device` and winecoreaudio's table
  had `unix_not_implemented` there. Steam's other recorders (process loopback, the overlay's audio
  hook, which does log `Audio hooked`) were never chosen.
- **Sound gone again the next evening.** With the loopback patch installed Steam logged `Recording
  system audio`, thousands of `Over 960 sample audio gap` lines and, once a minute, `Audio source
  [...]: init=1844674372578282328, ..., mixed=0, drop_before=0, drop_after=2880000`. That `init` is
  (2^64 - 3.479e11) / 10: a negative 100 ns time read as unsigned. `unix_get_capture_buffer` computed
  `stamp.QuadPart * 10000000 / freq.QuadPart`; Wine's counter is 100 ns ticks since boot
  (mach_continuous_time), the product leaves INT64 at 9.22e11 ticks = 25.6 hours and wraps every
  51.2 hours. At 92.8 hours of uptime: 3.3414e12 * 1e7 mod 2^64, as signed, / 1e7 = -3.479e11, the
  logged value. The night tests ran at 73 hours (a positive, wrong but steady value, which Steam
  accepts); the sign flipped at 76.9 hours, 04:58. `looptest rec` now reports it: 300 of 300 packets
  negative on the old driver, 0 on the new one.
- **Slow encoder.** The user's session: `Slow framerate: ... encode 27-54 ...` every second,
  SessionStats `AvgEncodeMS 31.7`, `SlowEncodePercent 65`, `AvgFPS 40.7`. The same Steam and game with
  the game in the background: encode 3 to 6 ms. gamepolicyd (`/usr/bin/log show --predicate 'process
  == "gamepolicyd"'`; `log` alone is a zsh builtin) had `Game mode enabled` for exactly the slow
  stretch, and runningboardd `[anon<steam.exe>] Set darwin role to: Background` at the same instant:
  launchservicesd swaps its role assertion from domain `com.apple.launchservicesd` to
  `com.apple.launchservicesd.gameconsole`, and
  `/System/Library/LifecyclePolicy/DomainAttributes/com.apple.launchservicesd.gameconsole.plist` maps
  every role but the focal one to `RBSRoleBackground`. A/B/A with the game frontmost: Game Mode on
  encode 50.5 ms (26 slow seconds of 25), `gamepolicyctl game-mode set off` 1 slow second, auto again
  38.9 ms. The other DomainAttributes files list what lifts a process back up; an app can get
  `com.apple.CoreAudio.HAL` `AudioHAL` (non-focal role) for itself by running audio I/O, and the
  game, which plays audio, holds exactly that. `gamepolicyctl game-mode set on` without a frontmost
  game does not switch the roles and proves nothing.

## The loopback bus (winecoreaudio)

macOS has no loopback device, and a Core Audio process tap needs the system audio recording
permission (a prompt, an Info.plist key, and with an ad-hoc signed app a new grant after every
update). The driver therefore carries the audio between Wine processes itself:

- A ring in POSIX shared memory per prefix (`/wlb1-<st_dev>-<st_ino>` of `WINEPREFIX`): float stereo,
  48 kHz, 65536 frames, a spin lock word, `head` (frames below it are valid for this lap) and the
  time of the last read. An all-zero object is a valid empty bus.
- Every render stream adds what its render callback just handed to CoreAudio, at the frame index of
  the callback's host timestamp (converted from any PCM/float format, 1 to 8 channels down-mixed,
  linear resampling when the stream is not 48 kHz). A stream that drifts 20 ms from its timestamps
  re-anchors. Nothing is written while no client has read for two seconds.
- A loopback client gets the device name `wine-loopback:<render device uid>` and a capture stream
  without an audio unit: a thread 20 ms behind the clock copies the ring into the usual `cap_buffer`,
  and the usual AudioConverter does the rate.
- Only audio played through Wine in the same prefix is captured (no Mac notification sounds).
- A packet's QPC position is the time its first frame was played: the reader's bus position less
  the frames waiting in cap_buffer and in the local buffer, converted from the host clock. Steps of
  exactly one period (0.01 ms error in `looptest`), 40 to 60 ms behind the read.
- A process with a loopback stream runs a silent output unit on the render device for as long as the
  stream exists (see "Slow encoder" above; `WINELOOPBACKNOKEEPALIVE` turns it off). runningboardd
  logs `Acquiring assertion targeting [anon<steam.exe>...] ... AudioHAL` when the stream starts.
- `WINELOOPBACKMUTE=always` or `loopback`: render streams play silence on the device while the bus
  still gets their audio (`loopback`: only while a client is reading). Not set by Gamify; `always`
  is what the unattended night tests ran with. Steam's own host mute (`HostPlayAudio`,
  `IAudioEndpointVolume::SetMute`) does nothing under Wine: mmdevapi's `AEV_SetMute` only stores the
  flag.

`src/looptest` (64- and 32-bit): `play <hz> <seconds> [amp] [rate ch bits [float]]` and
`rec <seconds> <out.wav> [event]`; `src/looptest/analyze.py` reads the WAV.

| Player | Recorder | Result |
|---|---|---|
| 48 kHz float stereo, 440 Hz, 3 s | polled, mix format | 3.000 s of 440.0 Hz, RMS 0.001414 for amplitude 0.002, 1318 periods, 0 glitches |
| 44.1 kHz 16-bit stereo, 1 kHz | polled | 2.500 s, 999.6 Hz, 0 glitches |
| 48 kHz 16-bit mono | polled | 2.500 s, both channels, 0 glitches |
| 96 kHz float stereo | event driven | 2.500 s, 1000.0 Hz, 0 glitches |
| 64-bit | 32-bit, and the reverse | 2.500 s, 0 glitches |
| two players (300 Hz 0.002 + 5 kHz 0.001) | polled | RMS 0.001562 (0.001581 expected), peak 0.00295 |
| `WINELOOPBACKMUTE=always` / `loopback` | polled | 2.000 s, 0 glitches |

## Verified with Steam, without a client

Steam's Game Recording uses the same overlay capture, encoder selection and audio recorder as Remote
Play, so it tests them with nobody at a phone: `"GameRecording" { "BackgroundRecordMode" "1" }` in
localconfig.vdf (written while Steam is stopped), then `steam.exe -applaunch 2322010`. Steam ran
from the `cross` CLI on `build/steam-root` with `WINELOOPBACKMUTE=always`, the Mac locked.

- `Created encoder X264 for codec 4`, `Capture method set to Game D3D12 RGB + libx264 high (8
  threads)`, `Recording new resolution 3440x1440 using bitrate 22000kbps`; overlay: `failed creating
  3440x1440 texture in format 103: 0x80070057`, `leaving the YUV conversion to the CPU` (with only
  the ntdll guard, and with `src/yuvguard` injected as well).
- `Recording system audio` with no failure line, `Audio source [Steinberg UR22C]: Signal levels:
  -41.9dB, -43.7dB`, `drop_before=0, drop_after=0`.
- The recording (DASH segments in `userdata/<id>/gamerecordings/video/bg_*`): H.264 High 3440x1440,
  AAC 48 kHz stereo. Main menu 78 s: 4676 frames = 59.9 fps, audio max -19.5 dB. Gameplay (the last
  save, standing in a cave) 30 s: 57.3 fps, every packet a real frame, 18.6 Mbit/s, GPU utilisation
  81%, steam.exe ~450% CPU, the game ~320%. The same with the display asleep (`pmset
  displaysleepnow`): 57.3 fps. A 24 s sample: `build/steam-link/gow-steam-capture-sample.mp4`.
- At the phone's size (`"VideoMaxHeight" "1320"` in the same section: the overlay scales on the GPU
  to 3154x1320, as it does for a client): 59.9 fps at the menu and 60.1 fps in the same gameplay
  spot over 30 s, 1799 of 1800 packets real frames, steam.exe ~310% CPU, the game ~256%, GPU 86%.
- The Metal HUD log writes nothing while the Mac is locked; frame rates come from the recording
  (repeated frames would be tiny packets).

From the phone, before the patches (hardware encoding off, `src/yuvguard` injected, 2 encoder
threads): `Game D3D12 RGB + libx264 main (2 threads)` at 2868x1202, 35 fps, capture 4.7 ms, encode 7
to 14 ms, 25 to 35 ms between game frames, dynamic bitrate around 12 Mbit/s; picture and controller
yes, no sound.

## From the phone, through iPhone Mirroring (2026-12-02 evening)

The user left iPhone Mirroring on; Steam Link was driven through it (computer use on the mirroring
window) while the Mac side was measured. Steam ran from the installed app's root, the game was
started with `steam.exe -applaunch 2322010` after the client had connected, and was brought to the
front with `build/tools/activate <pid>` for the Game Mode cases.

| | the user's session, 20:55 (before) | after both fixes, 21:26 |
|---|---|---|
| Capture | Game D3D12 RGB + libx264 main (8 threads), 2580x1080 | the same |
| AvgEncodeMS / SlowEncodePercent | 31.7 / 65 | 4.96 / 0 |
| AvgNetworkMS / SlowNetworkPercent | 19.5 / 45 | 12.8 / 0 |
| AvgFPS | 40.7 | 60.02 |
| steam.exe role while Game Mode is on | Background | unchanged (non-focal) |
| Audio source, per minute | mixed=0, drop_after=2880000, gap lines by the thousand | mixed=2880000, no drops, no gap lines |

The second column covers the menu and 40 s of gameplay with the game frontmost and Game Mode on
(0 `Slow framerate` lines).

What a mirrored phone cannot show: the picture quality. While it is mirrored the phone's Wi-Fi has
periodic stalls (ping from the Mac: median 3.4 ms, 7 of 80 over 60 ms, max 90 ms; `pmax` 92-96 in
Steam against 12-41 with the phone in the hand), the client reports `client video decoder overflow`
two or three times a second (once in the user's whole session) and Steam pins its target at 2.5
Mbit/s. The bitrate with the phone in the hand and both fixes is not measured yet.

A second run at 22:24 (final build, phone mirrored again, 45 s of gameplay with the game frontmost
and Game Mode on): AvgEncodeMS 4.18, SlowEncodePercent 0, AvgFPS 60.08, steam.exe never demoted,
`mixed=2880480` with no drops and no gap lines; SlowNetworkPercent 9.4, target still 2.5 Mbit/s,
the picture on the phone blocky at about 1.2 Mbit/s of video. A timestamped ping to the phone ran
alongside (`ping --apple-time -i 0.1`): 12% of 2114 pings over 40 ms, and 60% of the 96 overflow
reports came within 150 ms after such a stall (33% by chance). The audio is not what overflows the
client: the user's in-hand session sent the same codec 1 stream (as silence) with one report. The
game process ended at 22:28:16 by a normal exit while it was in front of the user (no crash
report), before the test closed it.

## The screen read (winemac.drv)

`src/patches/winemac-screen-read.patch`, in the installed app since 2026-12-02 22:42. The header of
the patch has the design; in short: every window surface's pixels are in a POSIX shared memory
object named after the prefix, the window and its owner, with the surface's place on the virtual
screen in a header, and a read of a surface-less display DC composes the visible top-level windows
from those objects. No macOS permission is involved and nothing outside the bottle is captured.

| Check | Result |
|---|---|
| `deskshot.exe` in a scratch bottle with Notepad open (another process) | 47.9% not black, the Notepad window where it is on the Mac's screen; 0.0% after `taskkill` |
| `deskshot.exe selftest` | window shown, moved (gone from the old place), resized, a half transparent layered window over it (7f807f exactly), both destroyed: 7 of 7 |
| `deskshot.exe bench`, 1512x949 | 0.6 ms a read with one window, 0.8 ms with Steam's |
| `deskshot.exe` in the user's bottle, Steam running | 95.0% not black: the whole Steam window |
| Steam Link on the mirrored phone, no game | `Desktop BitBlt RGB + libyuv + libx264`, 1512x950, capture 1.0 to 1.7 ms: Steam's library on the phone, the hover of a tile under Steam's cursor follows |
| `wclick.exe 336 693` (SendInput on the Play button) while the client is connected | God of War starts 3 s later, the stream switches to `Game D3D12 RGB` |

Not settled: taps on the phone. Driven through iPhone Mirroring, every tap and drag came out as a
left button press at one fixed point, the Mac's pointer position plus 417 px in x (`wclick.exe watch`:
`cursor 964,467 button DOWN`, then back to `547,467`), wherever the phone was touched; 417 is half
of 2346 - 1512, the client's canvas width less the desktop's. The user sat at the Mac through a
remote session at the time (1512x949 virtual display, the pointer held by that session), so this
may be the test and not Steam; with nobody at the Mac it is untested. A controller on the phone was
not tried against the desktop stream either.

The first two versions had bugs the self-test found: a resized window vanished (its old surface,
destroyed after the new one existed, unlinked the shared name: only the window's current surface
may), and constant alpha was ignored (win32u keeps it in the top byte of `alpha_bits`, and the
colour key as a pixel value, not a COLORREF).

## 1024x768 after the Mac's displays changed (win32u)

2026-12-02 23:02, the user's first session with the phone in the hand and all fixes: picture and
sound good, but the game "square", 1024x768 at most. Steam logged `setting capture size 1024x768`
from the moment the client connected. `src/dispmodes` in the bottle: `virtual screen 1024x768`,
`monitor WinDisc`, `device \\.\DISPLAY1 flags 0x1`, no modes, while macOS had the LG online, main,
3440x1440 with 46 modes. With `WINEDEBUG=+display,+system` the Mac driver's enumeration was right
(`add_source name 0001, state_flags 0x5`, `add_monitor 0 (0,0)-(3440,1440)`, `modes_count 234`) and
win32u then said `Failed to find monitor with path "DISPLAY\\Default_Monitor\\0001&0000"`, `Failed to
find primary source`. The registry of the running wineserver (`reg query` of `Hardware
Profiles\Current\System\CurrentControlSet\Control\Video`) had `Sources\0001` correct and a
`Sources\0012` left from the virtual display of the user's Screen Sharing session earlier that
evening (1512x949, at x = -1512 while both existed), and the index links `{guid}\0000` and `0001`
both resolved to `Sources\0012`. The header of `win32u-display-source-link.patch` has the mechanism:
`REG_OPTION_OPEN_LINK` without `OBJ_OPENLINK` opens the link's target, so an existing link was
never pointed at another source. Steam had been started during the remote session, which is when
index 0 got the virtual display.

| Check | Result |
|---|---|
| `dispmodes.exe repair` in the user's running bottle (deletes the two links, enumerates again) | 3440x1440 primary, 60 Hz, 234 modes; the running game stays at 1024x768 until it is restarted |
| Scratch bottle, old win32u: `dispmodes.exe break`, then `refresh` | `WinDisc` 1024x768, 0 modes: the stuck state |
| The same broken bottle, patched win32u: `refresh` | 3440x1440, modes back; `break` and `refresh` again: the same |
| `deskshot.exe selftest` on the patched win32u | 7 of 7 |
| Installed app after the install, Steam restarted | 3440x1440, 60 Hz, steam.exe has the app's win32u.so and winemac.so mapped |

The same 15 minutes are the first numbers with the phone in the hand (game at 1024x768): bitrate
target median 133 Mbit/s (3.6 to 152; mirrored it was pinned at 2.5), 33 `client video decoder
overflow` reports, one slow second, encode 2.6 ms, audio `mixed=2880000` every minute with no
drops and no gap lines. The user: the feed runs well and the sound works.

## Sound lost when the AirPods moved (2026-12-02 23:24)

The user's AirPods connected to the Mac at 23:18 (bluetoothd `deviceConnected`, Smart Routing) and
became its default output; Steam was restarted at 23:22 and took them as its default render
endpoint. At 23:24 the user streamed to an iPad wearing them: the first stream initialised on
`[System Windows] Recording on device: Yuval's AirPods Pro`, the AirPods then moved to the iPad,
and the streams at 23:25 and 23:31 logged `couldn't get mix format: 0x80004005`, `Failed to init
system audio recording: 1`, although macOS's default output was the Steinberg again by then
(mmdevapi keeps a process's default endpoint until something asks it to look again). The 23:31
stream also had `Slow framerate ... encode 37.35 / 57.40 / 71.00 (encode)`: no loopback stream, no
keep-alive, Game Mode had Steam in the background role again.

| Check (user's bottle, game running) | Result |
|---|---|
| `looptest.exe rec 2 x.wav polled AirPods`, driver before the fix | endpoint state 4 (not present), `GetMixFormat failed: 0x80004005` |
| the same, fixed driver | `mix format 48000 Hz 2 ch 32 bit float`, 3 s recorded with the game's audio in it (rms 0.0011 to 0.0014), 0 negative stamps; runningboardd `AudioHAL` on the recorder |
| `looptest.exe rec` on the default endpoint, both drivers | works, the game's audio in it |
| Installed app after the install (23:34), Steam restarted | the AirPods endpoint records; Steam's `DefaultAudioDeviceName` is `Steinberg UR22C` |

The user's next iPad stream (23:35, Big Picture, five minutes): `Recording on device: Steinberg
UR22C`, `mixed=2880000` every minute with no drops and no gap lines, bitrate target median 117
Mbit/s, 19 overflow reports, no slow seconds; the user: there is sound. Not tested: the AirPods
moving while a stream is running. The Mac plays the game's audio on its default output during a stream
(host mute does nothing under Wine), which is what invites the AirPods over: "Connect to This Mac:
When Last Connected to This Mac" in the AirPods' Bluetooth settings on the Mac stops that.

## A 16:9 picture from a 21:9 monitor (2026-12-02 23:36 to 2026-12-03 00:00)

The user's monitor is 3440x1440; a full-screen game renders 21:9 and the stream is 21:9 (2730x1142
to the iPad), letterboxed on a 4:3 or 16:9 client. macOS offers this monitor no 16:9 mode above
1920x1080 (`CGDisplayCopyAllDisplayModes` with duplicate low resolution modes: 960x540, 1280x720,
1600x900, 1920x1080).

What is built, `win32u-emulated-mode.patch` on top of Wine 10's own mode emulation:

- `HKCU\Software\Wine\X11 Driver`, `EmulateModeset` = `Y` (Wine's, read for every driver): the
  source offers win32u's own list up to the physical size (here 320x200 ... 1920x1080, 1920x1200,
  2560x1440, 3440x1440), `ChangeDisplaySettings` succeeds without touching the Mac's display and
  the bottle's monitor becomes the asked size.
- `EmulatedMode` = `2560x1440` (ours, same key): the size the primary display has from the first
  enumeration of a wineserver's life. A mode set with `CDS_UPDATEREGISTRY` did not survive a
  wineserver restart, and Steam has to see the size before it starts.
- `WINEEMULATEDMODE=2560x1440` in the environment (ours, since 2026-12-03): both options at once.
  A registry value has to be written by a Wine process and the wineserver has to exit before it
  counts (the display cache lives as long as the wineserver); the variable is there for the first
  process. **This is what Gamify uses**: the bottle setting `screen` (`cross bottle set <name>
  screen 2560x1440|off`, the Screen picker in the app's Performance box), mapped in
  `PerformanceSettings.environment`. A change counts once everything in the bottle has quit.
- The work area is mapped into the bottle's coordinates (it was 3440 wide on the 2560 monitor and
  Steam, maximized, hung 880 pixels off the screen).
- The screen read (`winemac-screen-read.patch`) reads in the bottle's coordinates: a window surface
  covering the real screen is a full-screen window and is read stretched back, any other is read
  scaled around the centre of the screen, nearest neighbour. Under such a mode win32u's scaling
  surface sits in front of the driver's, so a layered window's constant alpha and colour key are
  asked from the window.

Checked without a client: a scratch bottle driven only by the setting (no registry value): `monitor
\\.\DISPLAY1: 0,0 2560x1440`, `work area 0,30 2560x1410`, `deskshot.exe selftest` 0 failures,
`d3d11test.exe fullscreen` presenting over the whole 3440x1440 screen with the Mac's mode
untouched; `screen 1920x1080` gives a 1920x1080 monitor, `screen off` the Mac's 3440x1440 again.

**The user's iPad session on it, 2026-12-03 00:18 to 01:11** (registry values at the time, game set
to fill the screen by the user): `Maximum capture: 2560x1440`, `Game D3D12 RGB + libx264 main (8
threads)`, `Capture resolution set to 2560x1378` (the game's client area: 1440 less the menu bar
and a title bar, 1.86:1), audio complete in every logged minute, bitrate target median 191 Mbit/s,
controller working (client connected 00:05:38, game started 00:05:54), one `Slow framerate` line
(network). The user: "everything worked". **But the encoder is at its limit there**: Steam moved
its target between 59.9 and 29.95 fps 382 times in the 53 minutes, 52% of the time at 29.95; encode
time at the switches 16.7 ms median (18.9 ms when leaving 60, 11.4 ms when coming back), 9315
`X264: VBV underflow` lines. At 2580x1080 and 2.5 Mbit/s (the mirrored phone) the same encoder took
4 to 5 ms, so the bitrate, 76 times higher on the iPad's Wi-Fi, is the likely cost rather than the
27% more pixels; not separated by a measurement. Ways down, untried: the client's bandwidth limit
(Steam Link settings), `screen 1920x1080`, hardware encoding (not built).

On 2026-12-03/04 the two registry values were removed from the user's bottle and it was switched to
`screen = 2560x1440`; Steam started from the Gamify window sees the same monitor, work area and
window (`0,30 2560x1410`), screen read 97.0% not black.

Not checked: a borderless or exclusive full-screen game on it (the capture above is a window
filling the work area); the picture on the Mac's own screen (a full-screen game is stretched from
16:9 to 21:9, wrong for someone playing at the Mac); mouse positions and taps under the emulated
mode; more than one monitor; a Retina-mode bottle.

A windowed game is already 16:9 in the stream without any of this: Steam captures the game's own
back buffer (`Game D3D12 RGB`, `Capture resolution set to 1920x1080` at 23:42 with the game at
Windowed 1920x1080). The emulated mode is what gets a full-screen game and the desktop to 16:9, and
above 1080 lines. The other way, not built: a virtual display made with CGVirtualDisplay as the
Mac's main display while streaming (any size and aspect, also with the monitor off; private macOS
API).

## Big Picture and the controller (2026-12-02 23:41 to 23:50)

The user's report after setting the game to "FHD": either Steam jumps to Big Picture on connecting,
or there is a picture and the controller does nothing (the iPad shows the pad as connected).

- Steam switches the host to Big Picture whenever a Steam Link client connects with no game in
  front (`Window title set to Steam Big Picture Mode`, `Desktop BitBlt` at 2730x1142); under Wine
  and Rosetta that interface is slow. steamui.dll has `-nobigpicture` (`ComputeStartupMode: forcing
  desktopui via -nobigpicture` in the log when started with it). Since 2026-12-03 it is the bottle
  setting `bigPicture` (`cross bottle set <name> bigpicture off`, "Steam Big Picture" in the app's
  Performance box): `Runtime.steam(in:)` adds the flag on every Steam launch. The user's sessions
  on 2026-12-03 (00:05 and 00:18) ran on a Steam started this way and the user reported no Big
  Picture; when the game ended at 01:11:33 the title was `Steam Big Picture Mode` for 0.3 s and
  then `Steam`. Without Big Picture the client sees the desktop Steam window and needs taps to
  start a game.
- The dead controller is the Steam Input rule below. controller.txt: the 23:35 client left at
  23:41:04, the game was started at 23:41:41 with no client (`Opted-in Controller Mask for AppId
  2322010: fffc`, then `No cached sticky mapping in GetActionSetHandle. Native Steam Controller
  support won't work.`), the iPad connected at 23:42:25 (`Remote Device Found`, `Queueing
  activation for controller: 0 app: 2322010`): too late for a game that asks Steam Input for its
  action sets once, at start. The four reconnects that followed (23:43 to 23:44) alternated between
  Big Picture and the game. Order that works: connect, wait for the picture, start the game from
  the client.

## Things to know

- The stream follows Wine's foreground window. When the game loses focus Steam switches to the
  desktop capture (`Desktop BitBlt`), which shows Wine's own windows but not a D3DMetal game: black.
- On its Steam Deck path God of War Ragnarök sets up Steam Input when it starts: the client's
  controller works when the game is started from the client, not when the client connects to a game
  that is already running.
- `wclose.exe GoWR.exe` (WM_CLOSE) ends the game cleanly in 2 s; killing it makes Steam abort.
  `wkey.exe enter` presses a key in the bottle's foreground window (SendInput, also with the Mac
  locked). Both in `src/`, built to `build/`.
- The Steam Link app's "Enhanced 1080p" preset (the user's choice on 2026-12-02) asks for `Maximum
  capture: 2868x1080 120.00 FPS`; the encoder then runs at 2580x1080 and Steam moves its target
  between 30 and 120 fps with the timings.
- Before `winemac-screen-read.patch` the phone showed a black desktop whenever no game was running
  (`Desktop BitBlt`, 50 to 99% "frame loss" in the client's overlay): `src/deskshot` got nothing
  from BitBlt on `GetDC(NULL)` or on the desktop window's DC. With the patch it shows Steam's
  windows; a D3DMetal game that is not the foreground window is still a black rectangle in it.
- The audio goes out as codec 1 (about 2.6 Mbit/s next to the video in the client's overlay).
- `gamepolicyctl game-mode status|set auto|on|off` (Xcode) reads and overrides Game Mode;
  runningboardd logs every role change (`Set darwin role to:`).
- `cross run` and `cross steam` rewrite `AppDefaults\<exe>\Environment` from cross.json before every
  launch: a variable added with `reg add` is gone at the next launch, use `cross bottle env`.
- /usr/bin/perl, env and other SIP binaries strip `DYLD_*`; a library for `DYLD_INSERT_LIBRARIES`
  must be universal, or the arm64 `cross` refuses to start.

## Open

- The 16:9 screen and Big Picture off are bottle settings since 2026-12-03 (`screen`,
  `bigPicture`), confirmed by the user's iPad session ("everything worked"); the installed app got
  the new CrossApp and win32u.so on the user's "you can install everything" (2026-12-03 15:42, and
  2026-12-04 15:31 for a label fix), and `install-into-gamify.sh` now also copies and restores
  CrossApp. Open there: 60 fps does not hold at 1440p with the iPad's bitrate (see the 16:9
  section), and there is no release yet (committed on main 2026-12-04, not pushed).
- Confirmed by the user with the phone in the hand (2026-12-02 23:05): picture and sound. Not
  tested: the stream above 1080 lines (the client's "Enhanced 1080p" preset caps it at 2580x1080;
  3154x1320 held 60 fps in the recording path only), the game back at 3440x1440 in a phone session,
  another game, Game Recording kept on by a user, how the user starts games from the phone (the
  game was started 12 s after the client connected, by tap or controller).
- Installed after that without a separate yes from the user, while working on their reports:
  winecoreaudio.so at 23:34 (AirPods), winemac.so at about 23:54 (screen read under emulated
  modes), win32u.so at 23:57 and 23:59 (`EmulatedMode`, work area). Same script, same backup,
  signature verified each time.
- `win32u-display-source-link.patch` has been in the installed app since 2026-12-02 23:22 (the fifth
  runtime file `install-into-gamify.sh` copies, next to winecoreaudio.so, ntdll.so, winemac.so and
  the two gdi32.dll). On the installed build, with Steam running: two forced enumerations over the
  existing links keep 3440x1440, `{guid}\0000` resolves to `Sources\0001` (flags 0x5, 234 modes),
  and the stray `SymbolicLinkValue` value the old code wrote into the target is no longer there.
  A real display change (a Screen Sharing session coming and going) has not been repeated.
- The screen read leaves a killed process's shared surfaces behind until the next window surface is
  made in the prefix (`shared_dir_collect`); with no Wine process running that is until the next
  launch. Shaped windows (`SetWindowRgn`) are read as rectangles.
- The keep-alive covers a process that records loopback audio. A stream with audio switched off on
  the client, or one whose audio recording fails to start for another reason, would not have it;
  Game Mode would then throttle Steam again (seen at 23:31 before the mix format fix).
- A game's own render stream is still bound to the device it was opened on; what a game does when
  that device leaves is up to the game (not looked at for God of War Ragnarök).
- No release yet: it needs `scripts/build-winecx-full.sh` and the full DMG. On the user's Mac
  `build/steam-link/install-into-gamify.sh` copied the four files into the installed 0.16 app
  (originals in `~/Library/Application Support/Gamify/runtime-backup-0.16`, `restore` puts them
  back) and re-signed the bundle the way the updater does, because changed files break its resource
  seal. `runtime-version` was left at `winecx-full-d26fb92b3244`. On the app's root afterwards:
  `nv12test.exe` gets 0x80070057 for NV12 with nothing injected, `looptest` records a 32-bit player
  from a 64-bit recorder with 0 glitches, Steam logs on with the app's ntdll.so and winecoreaudio.so
  mapped. The GoWR.exe `DYLD_INSERT_LIBRARIES` variable for `src/yuvguard` is out of the bottle again.
- Gamify does not write `SoftwareEncodingThreadCount`; a bottle with a `cpus` limit gets 2 threads.
- Host mute while streaming (wire `AEV_SetMute` to the bus, or a bottle setting for
  `WINELOOPBACKMUTE=loopback`).
- 4K at 60 fps: libx264 under Rosetta at 3440x1440 already takes ~4.5 cores. Hardware encoding would
  need one of Steam's encoder APIs (NVENC, AMF, QSV) on top of VideoToolbox.
