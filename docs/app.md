# Cross.app: the macOS GUI (2026-10-16)
> Renamed to **Gamify** on 2026-10-17 (bundle id local.gamify.app, app/build/Gamify.app, data in
> ~/Library/Application Support/Gamify, logs in ~/Library/Logs/Gamify). Paths below that say Cross.app
> or local.cross.app are the old names.

A SwiftUI bottle manager on top of the same code as the `cross` CLI. It does not
have its own launch logic: every action asks `CrossCore` for an `Invocation` (program,
argv, envp, cwd). `cross` `execve()`s it and the app `posix_spawn()`s it.

![cx bottle with Steam running](screenshots/app-cx.png)

## Build and run

```sh
app/build.sh            # swift build -c release + wraps it into app/build/Cross.app
open app/build/Cross.app
```

- No Xcode project. `app/` is a Swift Package (swift-tools 5.9, macOS 14, executable
  target `CrossApp`) with a local dependency on `../cli` (product `CrossCore`).
  `build.sh` copies the binary into `build/Cross.app/Contents/MacOS/CrossApp`, adds
  `app/Info.plist` (bundle id `local.cross.app`) and signs it ad-hoc. `swift build` in
  `app/` alone builds the bare executable. Release build takes about 6 s.
- The app finds the checkout like the CLI does: it walks up from its own binary
  (`Project.locate`). Keep the bundle inside the repo, or set the root in
  Settings > Paths (stored in the `crossRoot` user default and passed to
  `Project.locate` as `CROSS_ROOT`, never to Wine).
- **macOS asks "Cross.app would like to access files in your Desktop folder"**,
  because the checkout lives on ~/Desktop. The app's first file access blocks until
  someone answers. The lookup runs off the main thread, so the window shows
  "Opening the Cross checkout…" in the meantime. With a plain ad-hoc signature,
  TCC pins the grant to the cdhash, so **every rebuild asked again**: an unanswered
  prompt left the first test launches with no window for minutes (main thread stuck in
  the TCC call). `build.sh` therefore signs with an explicit designated requirement
  `identifier "local.cross.app"`, so one Allow survives rebuilds (verified 2026-10-17: after one Allow, a debug build, i.e. a different binary, opened without a prompt).
  `CROSS_SIGN_IDENTITY=<identity> app/build.sh` signs with a real certificate instead
  (this machine has none).
- The first launch of a new build can take a few extra seconds anyway (system checks
  of the new binary).

## Structure

```
cli/Package.swift                 products: executable `cross`, library `CrossCore`
cli/Sources/CrossCore/
  Project.swift    root lookup (CROSS_ROOT, walk up from the binary, then the cwd);
                   CROSS_BOTTLES moves the bottles folder (the registry)
  Runtime.swift    winecx + D3DMetal environment (= scripts/winecx-env.sh)
  Bottle.swift     bottles/<name>, cross.json + .runtime fallback, list/load/save
                   (image-backed bottles are mounted here, see "Disk allocation")
  Storage.swift    per-bottle disk images: DiskImage (hdiutil), mount/unmount, resize,
                   move to/from an image, delete, requireIdle (see "Disk allocation")
  Location.swift   bottles kept elsewhere: link + .location file, unreachable-drive
                   messages, file system check, Move to (see "Bottles on other drives")
  Discover.swift   Eject, Find (search drives for bottles), Add, Remove from List
  Steam.swift      webhelper shim, ActiveProcess reset, lock cleanup, installer location,
                   bootstrap check (isBootstrapped, webhelperLog)
  SteamStatus.swift  Steam.status(in:): the bottle's Steam processes (libproc) + the newest
                   state of logs/connection_log.txt, and stuckReason (see "Steam status")
  SteamLibrary.swift  what Steam keeps on disk: KeyValues (.acf/.vdf text), installed apps
                   (appmanifest_*.acf in every library), installedApp(containing:), the
                   account (config/loginusers.vdf), licences (binary appcache/packageinfo.vdf)
  SteamCheck.swift Steam.check (see "Steam check"), the probe launch (steamProbe), runCapturing,
                   programLaunch (Steam games through steam://rungameid)
  Store.swift      Store model (Steam, Epic, GOG Galaxy, Battle.net): installer source and
                   cache, silent install, launcher, workarounds, running check; storeInstaller,
                   storeLaunch, installer (any .exe/.msi); CLI helpers runLogged,
                   bootstrapSteamWaiting (see "Stores and programs")
  Programs.swift   the Programs list: .lnk parser (ShellLink), Start Menu/Desktop scan,
                   programs.json, snapshot + recordInstall after an installer
  Process.swift    execReplacing / runWaiting / Invocation / spawnDetached / Termination
  Updater.swift    self-update: latest.json check, download + SHA-256, staging, detached
                   install helper (docs/updates.md)
  Commands.swift   one function per CLI command, returning an Invocation:
                   loadBottle, createBottle + wineboot, runExe, wineCommand, steam,
                   steamInstaller, steamBootstrap, steamShutdown, waitForBottle, kill,
                   environmentLines
cli/Sources/cross/main.swift      argument parsing + printing only
app/Sources/CrossApp/
  CrossApp.swift   App, AppDelegate (files opened with the app), sidebar (Find Bottles…,
                   found-on-drive banner), New Bottle sheet (Location)
  AppModel.swift   bottles, jobs (processes started from the app), all actions
  BottleView.swift bottle page: Disk row, actions, graphics picker, Stores box (Steam row
                   with its status), process list, log; StorageSheet, StorageSizeField
  AppModel+SteamCheck.swift  checkSteam (Steam.check off the main thread)
  SteamCheckView.swift  the Check… sheet on the Steam row
  AppModel+Location.swift  moveBottle, ejectBottle, mountBottle, forgetBottle, Find/Add,
                   drive mount/unmount notifications
  FindBottlesView.swift  the Find Bottles sheet
  AppModel+Stores.swift  installStore / launchStore, installProgram / addProgram /
                   removeProgram / launchProgram, refreshStoresAndPrograms, InstallPrompt
  ProgramsView.swift  the Programs box (list, Install a Program…, Add a Program… sheet)
  LogView.swift    NSTextView that tails the selected job's log file
  SettingsView.swift  General tab (tutorial), Environment tab (= `cross env`), Paths tab
  TutorialView.swift  first-run tutorial window (six steps, see below)
  Updates.swift    UpdateController (launch check, Check for Updates…), the toolbar's update pull-down,
                   Settings > General > Updates (docs/updates.md)
  HelpText.swift   every hover help (`.help`) text, by view (see "Hover help")
```

### CLI refactor check
`cross` behaves byte-for-byte as before the split. A script ran 21 invocations (usage,
`--help`, `bottle list`, `env cx`, `env cx --export`, `WINECX_GRAPHICS=wined3d|bogus`,
`WINEDEBUG`/`MTL_HUD_ENABLED` overrides, a non-winecx bottle, a missing bottle, every
missing-argument and unknown-option error) against the old binary and the new one,
copied to the same path (zsh puts the binary path in `$_`). All 42 stdout/stderr+exit
files were identical, both after the plain split and after main.swift moved onto
`Commands.swift`. `cross cmd cx /c ver` still prints Windows 10.0.19043.

### Process semantics in the app
`spawnDetached(_:output:onExit:)` (CrossCore/Process.swift): `posix_spawn` with
argv[0] = program and exactly the Invocation's envp. The cwd is set with
`posix_spawn_file_actions_addchdir_np` (as `cross run` chdirs before execve). stdin
is /dev/null, and stdout+stderr are appended to a log file. The child gets its own
process group, default signal handlers, an empty signal mask and
`POSIX_SPAWN_CLOEXEC_DEFAULT`. A background thread `waitpid`s and reports
`Termination` (exit code or signal). Output goes to a **file, not a pipe**, so a game or
Steam keeps running and logging after the app quits. This was checked: Steam's
`wine steam.exe` was reparented to launchd and stayed up. `cross bottle create`
(wineboot) and `bottle delete` use the same functions as the CLI.

Logs: `~/Library/Logs/Cross/<bottle>/<yyyyMMdd-HHmmss>-<label>.log`, starting with
`$ cd <cwd>` and `$ <program> <args>` lines written by the app.

The environment is inherited from the app's own process, as `cross` inherits the
shell's. From Finder that is launchd's environment. **`open` from a shell passes that
shell's whole environment** (including any tokens in it) to the app and so to Wine.
For a Finder-like launch from a terminal:
`env -i HOME=$HOME USER=$USER TMPDIR=$TMPDIR PATH=/usr/bin:/bin:/usr/sbin:/sbin open app/build/Cross.app`.

## What works (verified 2026-10-16, macOS 27.0.1, M4 Max)

- Build: `app/build.sh` with no warnings. The app launches, and window ids come from
  `scripts/listwindows.swift`. Screenshots are in docs/screenshots/.
- Sidebar: every directory in bottles/, settings from cross.json with the .runtime
  fallback (exactly `Bottle.list`, as in `cross bottle list`). Non-winecx bottles
  (steam11, steamcx, test) are listed as "bottle.sh only", with actions disabled. The
  list reloads when the app becomes active and on ⌘R.
- **Create bottle** (+ button: name, runtime winecx, graphics D3DMetal/wined3d): created
  `bottles/apptest` with `{"graphics":"wined3d","runtime":"winecx"}` plus `.runtime`.
  wineboot ran as a job with its log while the UI stayed usable. Afterwards
  `cross bottle list` shows it and `cross cmd apptest /c ver` works.
- **Graphics picker** (segmented, in the bottle header) rewrites cross.json
  (apptest switched to d3dmetal, sidebar updated). It applies to programs started
  afterwards.
- **Launch Steam in `cx`**: the same steps as `cross steam` (shim install, ActiveProcess
  reset via regedit, lock cleanup, `steam.exe -noverifyfiles -no-cef-sandbox`, cwd
  = Steam dir) ran off the main thread. The "Sign in to Steam" window appeared after
  about 4 s, then Steam auto-logged in and rendered the store
  ([screenshot](screenshots/steam-cx-from-app.png)). `lsof` confirmed the webhelper
  belonged to bottles/cx.
- **Run .exe**: the open panel starts in the bottle's drive_c and takes optional
  arguments. The same code path runs for an .exe dropped on a bottle page or opened
  with the app (`open -a app/build/Cross.app game.exe`, which runs it in the selected
  bottle; Info.plist declares `com.microsoft.windows-executable` as a Viewer type).
  Verified with `src/d3dtest/d3d11test.exe` in apptest: cwd = its dir, log shows
  "AMD Compatibility Mode", feature level 11_0, 120 frames at 59.7 fps (D3DMetal).
- **cmd**: "Command Prompt" opens Wine's console window (`wineconsole cmd`, because the
  CLI's `cross cmd` needs a terminal). The `cmd /c …` field runs a line with its output
  in the log: `ver` gives Windows 10.0.19043, exit 0.
- **Wine Configuration** (winecfg) and **Explorer** open their windows.
- **Kill Bottle** (`wineserver -k`) closed winecfg and the console in apptest. Per-job
  **Stop** sends SIGTERM to that process only.
- **Settings > Environment**: `Runtime.environmentLines`, the function `cross env`
  prints with, for any winecx bottle, with the `--export` format toggle. The
  "only variables Cross sets" filter (on by default) hides inherited variables. With
  it off, the output is the full `cross env`.
- **Settings > Paths**: root, runtime, D3DMetal, wined3d, shim and logs paths with
  existence checks, plus the root override and (since 0.6) the bottles folder override
  (see "Bottles on other drives").
- Delete bottle (sidebar context menu, with confirmation): `wineserver -k` + remove,
  like `cross bottle delete`.

## Not done / stubbed

- **Install Steam: verified end to end (2026-10-16) in `apptest`, from app buttons
  only.** One click on Install Steam ends at a rendered "Sign in to Steam" window
  ([screenshot](screenshots/steam-apptest-install-from-app.png)), about a minute with the
  cached installer. What was found and changed:
  - `SteamSetup.exe /S` (exit 0, ~3 s) installs only the 7 MB bootstrapper
    (`Steam.exe`, `bin`, `public`, `uninstall.exe`; no `bin/cef`).
  - The normal launch (`steam.exe -noverifyfiles -no-cef-sandbox`) **cannot** bootstrap:
    with -noverifyfiles the bootstrapper logs "Verification skipped", downloads
    nothing and shows a "Steam - Fatal Error" box. So "Launch Steam twice" would not
    have helped.
  - Without -noverifyfiles the first start downloads and installs the win32 then
    win64 client (~1.7 GB), restarting itself twice (the first wine process exits 42),
    then starts Valve's `steamwebhelper.exe`: "Sign in to Steam" appears but is black,
    as expected without the shim. `steam.exe -shutdown` + `wineserver -w` end it in
    about 6 s; the next normal launch installs the shim and renders.
  - The app now chains this. Install Steam: steam-setup job, then (exit 0) the
    **steam-bootstrap** job (`Runtime.steamBootstrap`: ActiveProcess reset, lock
    cleanup, `steam.exe -no-cef-sandbox`). It waits until `bin/cef/cef.win*` has a
    webhelper and `logs/webhelper.txt` ("webhelper launched") was written after the
    launch, plus 5 s, then runs **steam-shutdown** (`steam.exe -shutdown`),
    **wineserver-w** (`wineserver -w`) and the normal **steam** launch (shim, flags).
    Launch Steam on an installed but not bootstrapped bottle runs the same chain.
    While it runs the button reads "Setting up Steam…" and is disabled. Each step has
    its own log; the bootstrap log ends with "cross: client bootstrapped; restarting
    Steam with the webhelper shim". `lsof` confirmed the running webhelper is the shim
    from bottles/apptest.
  - Limits: the wait gives up after 30 min (alert, then Launch Steam retries).
    `wineserver -w` also waits for anything else running in the bottle (winecfg, a
    console). Not logged in, so the first post-login update was not exercised.
  - The CLI is unchanged: `cross steam` on a fresh install still launches with
    -noverifyfiles and hits the Fatal Error (fix by running
    `cross run <bottle> ".../Steam/steam.exe" -no-cef-sandbox` once, then
    `steam.exe -shutdown`). CrossCore only gained new functions; main.swift and the
    existing functions are untouched, so `cross` output is the same.
- I did not click through the open panel itself: it runs in a separate system process.
  Its code path is the same as drag-drop/`open -a`, which was verified.
- Only the winecx runtime is driven, same as the CLI. Bottles on gptk/wine11/sikarugir
  are shown read-only.
- Program list since 2026-10-20 (see "Stores and programs"); still no icons, no
  winetricks/DLL overrides UI, no free-form per-bottle env overrides (WINEDEBUG comes from the
  app's environment, or from Debugging mode since 2026-10-23; sync, HUD, AVX and the D3DM_* variables are Performance settings since
  2026-10-22, CPU cores (WINENCPU) and x87 acceleration (ROSETTA_X87_PATH) since 2026-11-06), no app icon.
- The job list is in memory only; logs stay on disk. A game started by Steam is
  Steam's child, not a job, so use Kill Bottle for it.
- The app bundle must stay inside the checkout, or have its root set in Settings.
  There is no installer or notarization.


## Runtimes (2026-10-17)
The app and the CLI drive every runtime in `Runtime.known` (winecx, winecx-full). The New
Bottle sheet offers the runtimes whose build exists (`Runtime.available(in:)`); a bottle keeps
the runtime in its cross.json and every launch resolves it with `Runtime.loadBottle(_:in:)`.
Settings > Runtimes shows both homes. winecx-full adds the GStreamer plugin variables.

## First-run tutorial (2026-10-17)

A six-step walkthrough in its own window ("Welcome to Cross", SwiftUI `Window` scene
with id `tutorial`, 640×600, not a sheet: the main window stays usable, so the bottle
the tutorial creates shows up in the sidebar while wineboot runs). Back / Next / Skip
Tutorial in the footer, Finish on the last step. Code: `app/Sources/CrossApp/TutorialView.swift`,
hooks in `AppModel` (`shouldOpenTutorialAtLaunch`, `newBottleNameError`,
`suggestedBottleName`, `installRosetta`, `recheckRosetta`; `createBottle` now returns its
wineboot `Job`). Written for someone who got the .app and knows nothing:
no paths of the checkout, no Wine jargon.

| Step | Content | Adapts to |
|---|---|---|
| 1 Welcome | What Cross is (Wine + D3DMetal, through Rosetta), what works (DX9–12, Steam, plain .exe) and what does not (kernel anti-cheat, drivers). | – |
| 2 Rosetta 2 | Why it is needed. | Installed (`Runtime.rosettaAvailable`): green check. Missing: **Install Rosetta 2…** runs `softwareupdate --install-rosetta --agree-to-license` through `NSAppleScript` "with administrator privileges" (the standard macOS password dialog), then `Runtime.recheckRosetta()`; when that returns true the tutorial moves on to the bottle step by itself. Also the command with Copy and **Check Again** buttons for a Terminal install. |
| 3 Bottles | What a bottle is (including its own disk of a chosen size, 64 GB to start). | No drivable bottle: "Create your first bottle" (name field, default `games`/`games2`…, runtime = `Runtime.preferred`, D3DMetal, disk = `Runtime.defaultStorageGB`; the runtime line is hidden when only one runtime is available). Bottles exist: a popup to pick one (with "Steam installed" hints) or "Create a new bottle". **Create Bottle** calls `AppModel.createBottle` and shows the wineboot job's status line and log inline. Rosetta or runtime missing: a warning instead of the form. |
| 4 Steam | What Install Steam does (installer, first start with the 1.7 GB client download and a black window, restart, sign-in window; Cross never sees the password). | Bottle from step 3 with no Steam: **Install Steam** (disabled while its wineboot still runs) = `AppModel.installSteam`, then the step shows the latest job's status and log while `steamSetup` contains the bottle. Steam installed: "already installed" (or "installed, sign in" when started from the tutorial) with a Launch Steam button. No bottle chosen: a hint. |
| 5 Run a game | Launch Steam, Run .exe…, drag-and-drop / open with Cross; graphics picker, winecfg/cmd/Explorer, Kill Bottle. | – |
| 6 Where things live | Bottles (`Project.bottles`), Logs (`~/Library/Logs/Cross`), Downloads (`Project.downloads`), each with a Show-in-Finder button; Settings (SettingsLink). Finish. | Paths come from the located project, so a bundled app shows Application Support, not a checkout. |

When it shows:
- First launch: `AppModel.shouldOpenTutorialAtLaunch()` returns true when the user default
  `tutorialShown` (domain `local.cross.app`) is not set, and sets it right away (closing the
  window counts as seen). `ContentView` opens the window once `isLocating` is false, i.e.
  after the Desktop-folder permission prompt, so the bottle step has a project.
- Replay: **Help > Cross Tutorial** (`TutorialCommands`) or **Settings > General > Show
  Tutorial Again**. "Show on Next Launch" there clears the flag.
- Reset for testing: `defaults delete local.cross.app tutorialShown`, or launch with
  `CROSS_RESET_TUTORIAL=1` in the environment (AppModel.init removes the key), e.g.
  `env -i HOME=$HOME USER=$USER TMPDIR=$TMPDIR PATH=/usr/bin:/bin:/usr/sbin:/sbin CROSS_RESET_TUTORIAL=1 open app/build/Cross.app`.

Verified 2026-10-17 (release build, `CROSS_RESET_TUTORIAL=1`, driven with System Events
clicks on the footer buttons): every step rendered
([1](screenshots/tutorial-1-welcome.png), [2](screenshots/tutorial-2-rosetta.png),
[3 pick](screenshots/tutorial-3-bottles-pick.png), [3 create](screenshots/tutorial-3-bottles-create.png),
[3 creating](screenshots/tutorial-3-bottles-creating.png), [3 created](screenshots/tutorial-3-bottles-created.png),
[4 install](screenshots/tutorial-4-steam-install.png), [4 progress](screenshots/tutorial-4-steam-progress.png),
[4 done](screenshots/tutorial-4-steam-done.png), [5](screenshots/tutorial-5-run.png),
[6](screenshots/tutorial-6-locations.png)). Create Bottle made `bottles/games`
(`{"graphics":"d3dmetal","runtime":"winecx"}`), wineboot exit 0 in about 15 s with its log in
the tutorial, the bottle selected in the main window and listed by `cross bottle list`.
Install Steam from the tutorial ran the steam-setup → steam-bootstrap → steam-shutdown →
wineserver-w → steam chain in `games` with the bootstrap log tailing inside the step, and
ended about 50 s later (cached installer) at a rendered "Sign in to Steam" window
([screenshot](screenshots/tutorial-4-steam-signin.png)); the step then read "Steam is
installed in 'games' and should be showing its Sign in window". The Rosetta-missing branch could not be
exercised on this machine (Rosetta is installed); its install path is the documented
`NSAppleScript` call followed by `Runtime.recheckRosetta()`. The New Bottle sheet also
defaults to `Runtime.preferred` and hides the Runtime picker when only one runtime is present.

Settings > Paths was reorganised for the packaged app
([screenshot](screenshots/settings-paths.png)): "Your data" (`Project.bottles`,
`Project.downloads`, logs), "Runtime" (only the available runtimes, D3DMetal, wined3d, the
shim, `Project.notices`, Rosetta 2 state) and "App" (bundled: just the runtime files
location) or "Checkout" (root plus the root override, shown only when not bundled).


## Steam status, stuck detection and Restart Steam (2026-10-17)

Background: a Steam that lost its connection (Mac asleep, network change) does not
recover by itself, and `steam.exe` is single-instance per prefix, so Launch Steam only
forwarded to the stale client: the user saw "NO CONNECTION" while the Mac, the account
and Wine's networking were fine. A `steamwebhelper_real.exe` can also outlive a crashed
or killed `steam.exe`. `cross kill cx` + a normal launch fixed it. The app now does that
itself, without the user knowing what wineserver is.

### CrossCore: `Steam.status(in:)` (`cli/Sources/CrossCore/SteamStatus.swift`)
- **Processes** (`Steam.processes(in:)`): every process whose working directory is inside
  the bottle's prefix, found with libproc (`proc_listallpids`,
  `proc_pidinfo(PROC_PIDVNODEPATHINFO)` for the cwd, `PROC_PIDTBSDINFO` for the start
  time) and `sysctl KERN_PROCARGS2` for the Windows command line. The environment of a
  Rosetta process is not readable from another process (`ps -E` shows nothing for them),
  but Wine keeps the unix cwd inside the prefix: `steam.exe` runs in its Steam dir and
  the webhelpers inherit it, `C:\windows\...` services run in drive_c/windows.
  `steam.exe -shutdown` requests are not counted as Steam. About 10 ms for 1000 pids.
  `Processes.hasOrphanWebhelper`: webhelper processes but no `steam.exe`.
- **Connection** (`Steam.connection(in:)`): the newest line of
  `Program Files (x86)/Steam/logs/connection_log.txt` that carries a state, i.e.
  `[2026-10-17 13:23:40] [Logged On, 4, 7] [U:1:…] …`. Only the last 128 KB are read;
  Steam rotates the file on start, so the newest session is always in it. States seen in
  cx: Connecting, Connected, Logging On, Logged On, Logging Off, Logged Off.
  `ConnectionState`: `.loggedOn`, `.connecting` (Connecting/Connected/Logging On) and
  `.loggedOff(name)` for everything else ("Logged Off", "No Connection", …), plus the
  reason when the log gives one ("Session Replaced", "Disconnected By Remote Host").
  The file has CRLF line endings; Swift treats `\r\n` as one Character, so the parser
  splits on `isNewline`, not on `"\n"` (that bug returned nil on the first try).
- **`Status.stuckReason`** (plain English, shown to the user):
  - an orphaned webhelper: "Steam's window process is still running, but Steam itself has quit.";
  - `steam.exe` older than 90 s (`Status.startupGrace`) and the newest state is
    `.loggedOff` with a timestamp after the process start: "Steam lost its connection at
    15:48 (Session Replaced).";
  - `.connecting` for more than 90 s: "Steam has been trying to connect since …".
  A fresh start is never stuck: the previous session's "Logged Off" line is older than
  the process, and the 90 s grace covers the connect. The 2026-10-17 incident would have
  matched the second rule: the newest state line was "Logged Off … Session Replaced" from
  the previous day, written after that steam.exe started, and the hourly
  `CClientJobGetClientUpdateHosts: failed to get updated list, error 3` lines that
  followed carry no state.

### App
- **Restart Steam** (`AppModel.restartSteam`), the button next to Launch Steam, with a job
  per step so the list shows the progress: `steam-shutdown` (`steam.exe -shutdown`),
  `wineserver-w` (up to 20 s, then the job is stopped), `wineserver-k` (to be sure: a
  stuck client or an orphan does not react to -shutdown), a second `wineserver-w` (up to
  10 s, so the new Steam does not race the dying server), then the normal `steam` launch
  (shim, ActiveProcess reset, lock cleanup). While it runs the button reads "Restarting
  Steam…" and the status line "Steam: restarting…" (`steamRestarting`).
- **Launch Steam checks first** (`AppModel.launchSteam`): when the client is bootstrapped
  it reads `Steam.status` off the main thread; if `stuckReason` is set the bottle page shows
  the alert "Steam looks stuck" with the reason and "Restart it? Steam quits and starts again;
  nothing is lost." (Restart Steam / Cancel, `steamStuckPrompt`). Otherwise the launch runs
  as before (a healthy running Steam just gets its window raised by the forwarding).
- **Status line** under the actions on the bottle page (only when Steam is installed):
  "Steam: installed, not running" / "running, starting…" (no state line yet for this
  process) / "running, connecting…" / "running, online" / "running, offline since 15:48" /
  "not running properly" (orphan), with a dot (grey, orange, green, red) and, when
  `stuckReason` is set, the reason and a small Restart Steam button. `BottleView` refreshes
  `model.steamStatus[bottle]` every 3 s in a `.task(id:)` loop while the page is shown.
- **Tutorial**, Steam step: one sentence pointing at Restart Steam for a Steam that shows
  "No connection" or stops responding.
- The CLI is unchanged (CrossCore only gained `SteamStatus.swift`).

### Verification status (2026-10-17, bottle `steamtest`)
`bottles/cx` (and every other bottle) disappeared from `bottles/` at 13:36:45 while this was
being built: the user had deleted them to free disk space (confirmed afterwards). With
the parent session's OK a new bottle **`steamtest`** (winecx, D3DMetal) was created with the
CLI and Steam installed from the app's Install Steam button (setup → bootstrap → shutdown →
wineserver -w → steam, about a minute, ending at "Sign in to Steam"). Everything below was
first verified signed out; the signed-in case was verified afterwards, see the last bullet.

Verified in the app (release build, driven with System Events clicks and screenshots):
- **Signed-in re-logon (verified 2026-10-17 14:47)**: with the user signed in to Steam in
  `steamtest` (logon 'OK' at 14:20), steam.exe was killed with
  `pkill -f 'steam.exe -noverifyfiles'` (the status line went to "installed, not running"),
  then Restart Steam was clicked in the app: jobs steam-shutdown, wineserver-w, wineserver-k,
  wineserver-w, steam ran in order, and connection_log.txt showed a fresh
  `LogOn() called` → `ConnectionCompleted` → `RecvMsgClientLogOnResponse() : 'OK'` three
  seconds after the new steam.exe started; the status line read "Steam: running, online"
  (green). Steam's saved refresh token survives the restart, so no sign-in is needed.
- **Status line**: "Steam: installed, not running", then after Launch Steam
  "Steam: running, connecting…" with the orange dot
  ([screenshot](screenshots/steam-status-running.png)); on the current build the signed-out
  states read "running, not signed in" (connection lines carry `[U:1:0]`).
- **Orphaned webhelper**: `pkill` of steam.exe takes the webhelper down with it at the
  sign-in window (SIGTERM and SIGKILL alike), unlike the incident on the signed-in cx. The
  orphan was reproduced by starting `steamwebhelper_real.exe --disable-gpu --single-process`
  alone in the bottle (`cross run`): `Steam.status` reported `orphan: true`, the status line
  turned red, "Steam: not running properly", with the reason and a Restart Steam button
  ([screenshot](screenshots/steam-status-stuck.png)).
- **Launch Steam on the stuck bottle** showed the alert "Steam looks stuck" with the reason
  and Restart Steam / Cancel ([screenshot](screenshots/steam-stuck-alert.png)); it waits for
  the click (checked for 24 s with no input: no job started). Restart Steam is the default
  button (Return accepts it).
- **Restart Steam** from the alert: no steam.exe, so the `-shutdown` step is skipped;
  `wineserver-w` ran into its 20 s limit (the orphan ignores -w) and was stopped (shows as
  "signal 15"), `wineserver-k` exit 0, the second `wineserver-w` exit 0 at once, then the
  `steam` job; the button read "Restarting Steam…" and the status line "Steam: restarting…"
  ([screenshot](screenshots/steam-restarting.png)). The "Sign in to Steam" window was back
  28 s after the click, `Steam.status` found steam.exe plus two webhelpers, the status line
  read "running, connecting…" ([screenshot](screenshots/steam-restarted.png)).
- **Log parser** on the real cx excerpts (CRLF): "Session Replaced" → loggedOff with that
  reason and the account; "user initiated logoff" → loggedOff, `isSignedOut`; `[U:1:0]` →
  no account. On the live cx before it vanished: steam.exe + 2 webhelpers found, "Logged On
  at 13:23:40", not stuck, 8 ms.

Found on the way:
- **`steam.exe -shutdown` with no client running starts the bootstrapper**, which verifies
  the whole install (no -noverifyfiles) for 3-4 minutes. `restartSteam` therefore runs the
  shutdown step only when a steam.exe is running, and stops it after 15 s.
- **After an unclean end Steam's next start often quits by itself** after 2-3 s: the job log
  shows "Looks like steam didn't shutdown cleanly, scheduling immediate update check",
  "Nothing to do", "Verification skipped", "Shutdown"; the start after that works. Seen on
  three of four starts after a kill or wineserver -k today. `startSteamAgainIfItQuits`
  (used by Launch Steam and by the restart's final step) watches the `steam` job for 15 s
  and starts it once more when it ended with no steam.exe left (log line "cross: Steam quit
  right after starting …"). While it watches, the button stays "Restarting Steam…".
- The `.alert` is not reachable through System Events (no sheet, no window); it was
  accepted with a Return keystroke. `click at {x,y}` needs assistive access for osascript.
- The user was clicking in the app during the first run (Restart Steam twice, Kill Bottle
  twice, windows moved between displays), which produced overlapping job chains in the
  logs of 13:45-13:49; nothing in them is a bug of the chain itself.

## Disk allocation (2026-10-19)

A bottle can get its own disk of a chosen size, like a VM's virtual disk, instead of a
folder that grows without limit. New bottles get one by default (64 GB, or the free
space when the disk has less); existing bottles stay plain folders and load unchanged.

### Design

An image-backed bottle `foo` is an APFS sparse bundle next to its mount point:

```
bottles/foo.sparsebundle      hdiutil create -type SPARSEBUNDLE -fs APFS -size 64g -volname foo
                              + hdiutil resize -size 64g (a fresh image's volume is ~200 MB
                                short of -size; after the resize it is exactly 64 GiB)
bottles/foo/                  hdiutil attach -nobrowse -noautoopen -mountpoint bottles/foo
                              (not in Finder's sidebar, no window). While unmounted it holds
                              only .gamify-disk-image (the image's file name), written by
                              every mount, so a missing image is reported, not shown as an
                              empty folder bottle
bottles/foo/cross.json        inside the volume, as before, plus
                              "storage": {"image": "foo.sparsebundle", "sizeGB": 64}
bottles/foo/.metadata_never_index   keeps Spotlight off the volume (it would hold it busy)
```

- A bottle is image-backed exactly when `bottles/<name>.sparsebundle` exists; nothing else
  needs to be stored to find it (no sidecar file inside the bundle). The volume's own
  size (statfs) is the live value shown everywhere; `storage.sizeGB` records what was set.
- Sparse: the image takes only what was written (a fresh bottle: 1.7 GB). Deleting files
  inside the bottle does not shrink it by itself; `hdiutil compact` (run by every resize,
  also "resize" to the same size) gives the space back (0.2 s, reclaimed 8.2 GB in a test).
- Windows sees C: (drive_c on the volume) as a drive of the allocated size:
  `GetDiskFreeSpaceExW("C:\\")` = 10.00 GB for a 10 GB bottle, and a write past the end
  fails with ERROR_DISK_FULL (112). Wine's `fsutil` has no `volume diskfree` and WMI's
  `Win32_LogicalDisk.Size` is a constant (82252800000 for every drive); `dir C:\` shows
  the real free bytes.
- Units: whole GiB, called GB as hdiutil (`64g`) and Windows do. Minimum 8 GB, maximum
  what the bottle already uses plus the free space of the disk the image is on
  (`volumeAvailableCapacityForImportantUsage`, which counts purgeable space as Finder does:
  358 GB here while `df` said 51 GB).
- Mounting is lazy: `Bottle.load` and `Bottle.list` attach an image whose mount point is
  not a mount point (statfs `f_mntonname` == realpath of the prefix), so the CLI and the app
  work after a reboot or an `hdiutil detach`. `Bottle.list` shows image bottles even when
  they cannot be mounted (`Bottle.storageError`); the app shows an error page with Try
  Again, `cross bottle list` an "unavailable: …" column.
- Failure modes handled: image missing (marker left, error names the image); attach fails
  (error from hdiutil); image already mounted elsewhere (found with `hdiutil info -plist`,
  ejected and mounted at the bottle; if that eject fails because something uses it, the
  error says where it is mounted); files in the unmounted mount point (refused, they would
  be hidden under the volume).

### Operations (CrossCore `Storage.swift`, used by the CLI and the app)

| Operation | Steps |
|---|---|
| create (`createBottle(name:config:storageGB:)`) | range check, image create + resize, marker, attach, cross.json, then wineboot as before |
| resize (`resizeStorage`) | `requireIdle`, check the range (shrink only to at least the used space, rounded, plus 1 GB), detach, `hdiutil resize -limits` minimum when shrinking, `hdiutil resize -size Ng`, `hdiutil compact`, attach (also after a failed resize), update `storage.sizeGB` |
| folder -> image (`moveToImage`) | `requireIdle`, measure the folder, need its size + 1 GB free, create the image and attach it at `bottles/.<name>.moving`, `ditto` (keeps dosdevices symlinks, modes, xattrs), compare both trees (every relative path with kind, file size and symlink target), detach, rename the folder to `bottles/.<name>.folder`, mount the image at the bottle, write `storage`, remove the backup. A failure before the swap removes the image and leaves the folder untouched; after it, the folder is put back |
| image -> folder (`moveToFolder`) | `requireIdle`, `ditto` the volume into `bottles/.<name>.moving`, compare, eject, move the image aside, swap the folder in, drop `storage`, delete the image |
| delete (`deleteBottle`) | `wineserver -k` (+ `-w` for images), eject (forced if need be), remove the image and the mount point |

`requireIdle` refuses while Windows programs run in the bottle: processes whose cwd is in
the prefix (`Steam.bottleProcesses`) and, for programs started from elsewhere (a `cross
cmd` from a shell keeps the shell's cwd), the bottle's wineserver answering on
`/tmp/.wine-<uid>/server-<dev>-<inode>/socket` (connect succeeds only while it runs). A
server that only lingers after its last program is waited for up to 10 s (it writes the
registry files when it exits, so the volume must not be ejected under it).

hdiutil notes (macOS 27.0.1): every `hdiutil create/attach/detach/resize` prints a warning
that it is deprecated in favour of `diskutil image …`, and still works; CrossCore filters
the warning out of error messages. `hdiutil resize` on an attached image fails with
"Resource temporarily unavailable (35)", by path and by /dev/disk, hence detach first; it
takes ~0.4 s and the APFS container and volume follow (grow and shrink). Attaching an image
that is attached at another mount point fails with "Resource busy"; at the same mount point
it is a no-op. All of it runs as the normal user (no sudo).

### CLI

```
cross bottle create <name> [--storage <GB>|unlimited]   (default 64 GB, capped by free space)
cross bottle set <name> storage <GB>      resize an image bottle, or move a folder bottle into a new image
cross bottle set <name> storage unlimited move an image bottle back into a folder
cross bottle set <name> --storage <GB>    same
cross bottle list                         last column: folder (no limit) | image 1.7 GB used of 10.0 GB | unavailable: …
cross bottle delete <name>                also ejects and removes the image
```

### App

- **New Bottle sheet**: a Disk section with "Its own disk" (default) / "Unlimited (a plain
  folder)" and a Size row (slider over the allowed range, whole-GB field, stepper). Create
  is disabled outside the range. With less than 8 GB free only the folder is offered.
- **Bottle page**: a Disk row under the header. Image bottles: a bar with used / allocated
  and free ("1.7 GB of 10.0 GB used, 8.3 GB free"; orange above 75 %, red above 90 %),
  refreshed with the Steam status every 3 s (`AppModel.refreshStorage`), and **Change…**.
  Folder bottles: "Folder, no size limit · N GB free on this Mac" and **Move to a Disk
  Image…**. While an operation runs the row shows its step ("Creating a 9 GB disk image…",
  "Copying 3.2 GB of 11 GB…", "Verifying the copy…"), the sidebar shows the spinner, the
  action buttons are disabled and `AppModel.start` refuses launches in that bottle.
- **StorageSheet** (Change… / Move to a Disk Image…): the current use, the Size row, Resize
  or Move, and for image bottles **Move to a Folder (no size limit)**.
  `AppModel.setStorage` refuses with an alert while jobs, Windows processes or the
  bottle's wineserver run ("Quit them (or use Kill Bottle)"), then runs the CrossCore
  operation off the main thread.
- Sidebar subtitle: `winecx · d3dmetal · 10 GB` for image bottles, "disk image
  unavailable" when it cannot be mounted. Delete Bottle goes through `Runtime.deleteBottle`.

### Verified (2026-10-19, CROSS_BOTTLES in a scratch dir, runtimes from the checkout)

| Check | Result |
|---|---|
| `cross bottle create st10 --storage 10` | image + wineboot in 18 s; `bottle list`: image 1.7 GB used of 10.0 GB; bundle 1.7 GB on disk |
| Windows' view | `GetDiskFreeSpaceExW`: C: total 10.00 GB (10737418240 bytes), free 8.27 GB; `dir C:\`: 8,884,961,280 bytes free |
| write past the end | a test exe writing 9 GB to C:\big.bin: "WriteFile failed after 8.23 GB: error 112 (ERROR_DISK_FULL)"; the bottle kept working |
| grow | `cross bottle set st10 --storage 20`: 1.2 s, Windows C: total 20.00 GB |
| shrink | to 5: "below the minimum of 8 GB"; with 7.7 GB used, to 8: "below the minimum of 9 GB"; to 12: done, C: 12.00 GB; same size again: compacted 7.8 -> 1.7 GB on disk |
| busy | resize while `cross cmd st10 /c ping -n 25 …` ran (cwd outside the prefix): refused after 10 s ("its wineserver is still up"); afterwards it worked |
| reboot simulation | `hdiutil detach bottles/st10`, then `cross cmd st10 /c ver`: remounted, Windows 10.0.19043 |
| mounted elsewhere | `hdiutil attach -mountpoint elsewhere`: list ejected it and remounted at the bottle; with a shell cd'd into it: listed "unavailable: … already mounted at … cannot be ejected (… Resource busy)"; next list after the shell left: fine |
| stray files / missing image | a file in the unmounted mount point: refused with its name; image moved away: "the disk image of 'st10' (st10.sparsebundle) is missing"; moved back: fine |
| folder -> image -> folder | 1.7 GB folder bottle `fb` to a 9 GB image (7.6 s), C: 9.00 GB, exes ran; back to a folder (5 s), runs, cross.json without `storage`, nothing attached. A 5.7 GB folder bottle (4 GB payload) to a 12 GB image: 8.6 s, payload intact, C: 12.00 GB |
| delete | image bottle, image bottle mounted elsewhere, folder bottle: nothing left in bottles/, `hdiutil info` and `mount` show nothing |
| existing bottles | checkout `steamtest` (folder, 21 GB) and the 0.3 app's `Steam` bottle list as "folder (no limit)"; `cross cmd steamtest /c ver` runs; steamtest's cross.json byte-identical |
| app | `app/build.sh` builds; New Bottle sheet, bottle page (image and folder), StorageSheet, a move and a resize driven through `AppModel.setStorage`, the unavailable-image page and Delete Bottle checked with window screenshots (a test copy with its own bundle id, sheets opened by a temporary launch hook that is not committed) |

Not verified: converting a bottle above ~6 GB (the cx-sized 11 GB case). The Mac had
25 GB free during the test while the user's Steam download was filling the disk, so the
21 GB `steamtest` copy was not attempted; at the measured ~0.7 GB/s an 11 GB bottle
takes ~17 s plus the comparison. The tree comparison checks paths, kinds, sizes and
symlink targets, not file contents (ditto is trusted for the bytes). Clicking through
the sheets by hand was not done (no UI automation access); their actions were exercised
through the same AppModel calls.


## Bottles on other drives (2026-10-20)

![a bottle whose drive is not connected](screenshots/bottle-drive-not-connected.png)

A bottle can live outside the bottles folder, e.g. on an external drive, and run from
there. The bottles folder stays the registry of bottles: a bottle kept elsewhere is
reached through a symlink in it, so every existing code path (Bottle.list/load, process
detection by cwd, Programs, Stores, Storage, WINEPREFIX) works unchanged.

### Layout

```
folder bottle `foo` kept in /Volumes/Ext/Games:
  bottles/foo                 -> /Volumes/Ext/Games/foo              (symlink)
  bottles/foo.location           "/Volumes/Ext/Games/foo"           (the target's real path)
image-backed bottle `bar` kept in /Volumes/Ext/Games:
  bottles/bar.sparsebundle    -> /Volumes/Ext/Games/bar.sparsebundle (symlink)
  bottles/bar                    the mount point, local like every image bottle's
  bottles/bar.location           "/Volumes/Ext/Games/bar.sparsebundle"
  bottles/.bar.ejected           only after Eject (see below)
```

- cross.json stays inside the bottle. `Bottle.location` is the target (nil for a bottle in
  the bottles folder); `Bottle.home(in:)` the folder that holds it.
- `Bottle.list` follows links (`URL.isDirectoryKey` is false for a symlink, so entries are
  checked with `fileExists(isDirectory:)`) and also lists names that only have a
  `.location` file or a dangling link. Paths are compared as real paths (realpath(3)):
  `Steam.bottleProcesses` already matched the cwd against the prefix's real path.
- **Drive not connected**: the `.location` file names the target even when the link
  dangles, so the bottle is listed with `storageError` "'foo' lives on /Volumes/Ext which
  is not connected" (a target under /Volumes whose volume is not a mount point), or "is
  missing from <folder>" when the drive is there but the bottle is not. The app shows the
  page above (Try Again, Remove from List) and the sidebar says "Ext not connected".
  Nothing is deleted or recreated automatically. The app reads the list again when a drive
  is mounted or unmounted (NSWorkspace notifications), so a bottle comes back by itself.
- **File systems**: a folder bottle needs APFS or Mac OS Extended (statfs `f_fstypename`
  apfs/hfs). A Wine prefix holds symlinks (dosdevices/c: -> ../drive_c, z: -> /) and relies
  on Unix permissions, which exFAT, FAT and NTFS do not have; network shares are refused
  for folders too. A disk image works on any writable file system (a sparse bundle is a
  folder of 8 MB band files with APFS inside): verified on exFAT. On exFAT macOS keeps
  extended attributes in `._*` files next to every file (FileManager does not list them);
  a move off exFAT deletes the ones ditto copied. A fresh image on exFAT reported 3.5 GB
  used inside (1.7 GB on APFS) while taking 1.7 GB on the drive.
- **Eject**: an image bottle on another drive stays mounted once used, and macOS then
  refuses to eject that drive ("dissented by diskimages-helper"). Eject (bottle page >
  Move to… > Eject, sidebar menu, `cross bottle eject`) unmounts the image and writes
  `bottles/.<name>.ejected`, so listing the bottles (the app does it every time it comes to
  the front) does not mount it again; the bottle shows "ejected" with a Mount button, and
  using it (`Bottle.load`: cross cmd, launching anything) mounts it and removes the flag.
  A folder bottle needs no eject: once its programs are closed the drive ejects normally.
- **Ownership**: Wine refuses a prefix owned by another uid ("not owned by you"). A drive
  from another Mac keeps that Mac's uid unless the volume ignores ownership (the default
  for most external drives); Add checks this for folder bottles and says what to do
  (Get Info > "Ignore ownership on this volume"). Image bottles are mounted by hdiutil with
  `noowners`, so they are not affected.

### Operations (CrossCore `Location.swift`, `Discover.swift`)

| Operation | Steps |
|---|---|
| create (`createBottle(…, location:)`) | `checkLocation` (exists, real path, not inside the bottles folder or a bottle, writable; the bottles folder itself = default), folder bottles: file system check, `<folder>/<name>`, link + `.location`, cross.json; image bottles: `hdiutil create` at `<folder>/<name>.sparsebundle`, link, `.location`, mount at bottles/<name>. Sizes: `storageRange`/`defaultStorageGB` take `home:` = the chosen folder, so the limit is that drive's free space |
| move (`moveBottle(_:to:)`) | `requireIdle`; folder: `ditto` into `<target>/.<name>.moving`, compare trees, rename to `<target>/<name>`, then swap the entry (a real folder is renamed to `bottles/.<name>.folder` first; a link is replaced with one rename(2); back to the default folder the link is removed and the copy takes its place), `.location` updated or removed, original deleted. Image: eject, `ditto --norsrc --noextattr --noacl --noqtn` the whole .sparsebundle, compare, swap the same way, mount from the new place, delete the old image. Failures undo the steps done so far and remount the original |
| folder <-> image while elsewhere | `moveToImage` creates the image next to the folder (same drive) and links it; `moveToFolder` puts the folder next to the image and refuses on exFAT |
| delete | data at the target, link, `.location`, mount point; a bottle whose drive is not connected loses only its entries (its data cannot be reached, so it is left alone; the CLI and the app say so) |
| eject / mount | see above |
| find (`Bottle.find`) | the connected local, writable volumes under /Volumes except the startup disk (`searchableVolumes`; network shares only when chosen as a folder), or chosen folders, 3 levels deep, not into packages or hidden folders: folders with drive_c + system.reg/cross.json, and .sparsebundle images, attached read-only at a temporary mount point for a moment to read their cross.json (images without one are not bottles and are skipped). Each result says whether it is already listed (real paths of the bottles folder's entries) |
| add (`addBottle(at:name:)`) | link + `.location` under the folder's name or another one; an image's `storage.image` is renamed when added under another name; refused when it is already listed, the name is taken, the folder is not a prefix, the file system cannot hold folders, or the owner check fails |
| remove from list (`forgetBottle`) | unmount (image), remove link(s), `.location`, mount point and flag; the data stays |

### Bottles folder (Settings > Paths)

`Project.bottlesOverride` (from `CROSS_BOTTLES`; the app sets it from the `bottlesFolder`
user default, Settings > Paths > Bottles folder, Choose… / Reset to Default) replaces
`<dataDir>/bottles` as the registry: new bottles go there and the list is read from there.
Since 0.6 `CROSS_BOTTLES` moves only the bottles; downloads stay in the data dir (before,
its parent became the data dir). Bottles in the old folder are not listed while another
folder is set; the help text says to reset the setting or move them first. To keep one
bottle elsewhere, use its location instead (it stays in the list).

### CLI

```
cross bottle create <name> [--storage <GB>|unlimited] [--location <folder>|default]
cross bottle set <name> location <folder>|default   move (verified copy, then swap)
cross bottle list            "  (in /Volumes/Ext/Games)" after bottles kept elsewhere;
                             "unavailable: 'foo' lives on /Volumes/Ext which is not connected"
cross bottle eject <name>    unmount an image bottle until it is used again
cross bottle find [<folder>...]   default: every connected local drive
cross bottle add <folder|image> [--name <name>]
cross bottle forget <name>   take a bottle kept elsewhere off the list, keep its files
cross bottle delete <name>   removes the data at the target too (only the entries when unreachable)
```

### App

![New Bottle with a location on a drive](screenshots/new-bottle-location.png)

- **New Bottle**: a Location section: "Bottles folder" or a folder picked with Choose…
  (NSOpenPanel, can create folders; the footer names the exact target). The Disk size
  range and default follow the chosen drive's free space. On a drive that cannot hold a
  folder bottle, "Unlimited (a plain folder)" shows why and Create is disabled; choosing
  such a drive switches to "Its own disk".
- **Bottle page**: the header shows where the bottle really is; the Disk row says "on
  Ext" (or "in the bottles folder") with a **Move to…** menu: Choose a Folder… (refused
  with an explanation for a folder bottle and an exFAT target), The Bottles Folder, and
  Eject for an image bottle kept elsewhere. Progress shows in the row like a disk move.
  Unavailable bottles get a page per cause: drive not connected (Try Again, Remove from
  List), ejected (Mount), image cannot be opened (Try Again).
- **Sidebar**: an external-drive icon and "on Ext" for bottles kept elsewhere ("Ext not
  connected", "ejected"); context menu Eject and Remove from List…; Delete Bottle says
  what it will remove. **Find Bottles…** at the bottom of the sidebar (also in the File
  menu) opens the sheet below; when a drive is connected while the app runs it is searched
  and a banner offers the bottles that are not listed yet (Review… / Dismiss).

![Find Bottles](screenshots/find-bottles.png)
![banner after connecting a drive](screenshots/bottle-on-drive-banner.png)

### Verified (2026-10-20, CROSS_BOTTLES in a scratch dir, runtimes from the checkout)

The "external drive" was a 20 GB APFS sparse bundle attached at /Volumes/TestDrive
(`hdiutil attach -mountpoint /Volumes/TestDrive` works without sudo), unplugging was
`hdiutil detach`; the exFAT drive an 8 GB `hdiutil create -fs ExFAT` image at
/Volumes/TestExFAT. Test bottles 8 GB images / ~1.7 GB folders.

| Check | Result |
|---|---|
| create on the drive | `bottle create extf --storage unlimited --location /Volumes/TestDrive/Games` (17 s) and `exti --storage 8` (16 s); links + `.location` in bottles/, data on the drive; `cross cmd <b> /c ver`: Microsoft Windows 10.0.19043 in both |
| list | `folder (no limit)  (in /Volumes/TestDrive/Games)`, `image 1.7 GB used of 8.0 GB  (in …)` |
| process detection through the link | notepad.exe copied as Epic's EpicGamesLauncher.exe and as Steam's steam.exe: `cross store launch <b> epic` -> `cross store list <b>`: epic running (both bottles), steam running then installed after kill; `set location` while it ran: refused ("cannot move the bottle while programs run in 'extf' (epicgameslauncher.exe, …)") |
| unplug | plain `hdiutil detach /Volumes/TestDrive` with exti mounted: refused, "dissented by … diskimages-helper" (what Finder would hit, hence Eject); after unmounting it: ejected; list: both "unavailable: 'extf' lives on /Volumes/TestDrive which is not connected"; `cross cmd` refuses with the same text; app page screenshot above |
| plug back | list fine, `cross cmd` works in both; in the running app the page switched back by itself (mount notification) |
| eject | `cross bottle eject exti`: unmounted, list "ejected …", drive then ejects cleanly; after re-attaching it stays ejected until `cross cmd exti` mounts it |
| another Mac (second bottles folder) | `cross bottle find`: both found "not listed" (0.7 s, image looked into read-only); `bottle add …/extf --name extf2` and `add …/exti.sparsebundle`; adding extf again: "already listed as 'extf2'"; both run; `forget` both: entries gone, data and the first registry untouched |
| move, folder | default -> drive (1.7 GB, 4.4 s), drive -> another folder on it, drive -> default; runs after each |
| move, image | default -> drive (2.9 s), drive -> another folder, drive -> default; runs after each |
| convert while elsewhere | located folder -> 8 GB image next to it, located image -> folder next to it; both run |
| delete | located folder and (ejected) located image: data, links, `.location` gone, `hdiutil info` shows nothing left; with the drive unplugged: only the entries removed ("its data … could not be reached and was not touched"), Find saw both again afterwards |
| exFAT | folder bottle: refused on create, on move and on image -> folder ("/Volumes/TestExFAT is formatted as exFAT, which cannot hold a folder bottle …"); image bottle: created and boots (`/c ver`), moved onto exFAT and off again (no `._` files left on APFS) |
| size limit follows the drive | exFAT drive with 6.4 GB free: `--storage 9 --location /Volumes/TestExFAT` refused ("at most 8 GB"), the same in the default folder (12 GB free) accepted |
| bottles folder override | `bottlesFolder` user default set to a second folder: the app listed only that folder's bottle; key deleted afterwards |
| app | `app/build.sh`; screenshots of the New Bottle Location choice, the not-connected page, the drive banner and Find Bottles (launched with an uncommitted hook that opens the sheets; the app was started with CROSS_ROOT/CROSS_BOTTLES in its environment) |

Not verified: a real USB/Thunderbolt drive and pulling it out while an image bottle is
mounted (simulated only with `hdiutil detach`; a forced detach of a volume holding a
mounted image was not tried); a drive from a real second Mac with a different uid (the
owner check is written from Wine's rule, not exercised); HFS+ (treated like APFS); NTFS
and network shares beyond the type check; clicking Add / Move to… / Eject in the app by
hand (no UI automation; the same CrossCore calls were run from the CLI).

## Stores and programs (2026-10-20)

![bottle page with the Stores and Programs boxes](screenshots/bottle-stores-programs.png)

### Stores
`Store` (cli/Sources/CrossCore/Store.swift) describes a launcher: official installer source
and its cache in `downloads/<id>/`, unattended install arguments, the launcher exe under C:
(first existing of a list), launch arguments, registry workarounds (written with regedit before
the install and before every launch), folders of stale locks to empty before a launch, the exe
names that mean "running" (a libproc scan of the bottle, as for Steam), plain-English notes and
a known issue. `Store.all` = steam, epic, gog, battlenet. Steam is in the list for the CLI and
the UI, but its install and launch keep their own code paths (`isSteam`): `steamInstaller` +
the bootstrap chain, `Runtime.steam` with the shim and `-noverifyfiles -no-cef-sandbox`,
`Steam.status`, Restart Steam; none of that changed.

| Store | Installer (checked 2026-10-19) | Install | Launcher | Workarounds | Result |
|---|---|---|---|---|---|
| Steam | `cdn.cloudflare.steamstatic.com/client/installer/SteamSetup.exe` | `/S` + bootstrap chain | `Program Files (x86)/Steam/steam.exe` | shim, flags (unchanged) | sign-in window |
| Epic Games Store | `launcher-public-service-prod06.ol.epicgames.com/launcher/api/installer/download/EpicGamesLauncherInstaller.msi` (303 to EpicInstaller-20.3.3.msi, 264 MB) | `msiexec /i … /passive /norestart`, 28 s | `Program Files/Epic Games/Launcher/Portal/Binaries/Win64/EpicGamesLauncher.exe -SkipBuildPatchPrereq` | none needed | first start self-updates (EpicGamesUpdater window, restart with -ForcedRestart), then **"Sign in to Epic Games" renders** ([screenshot](screenshots/store-epic-signin.png)) |
| GOG Galaxy | URL read from `remote-config.gog.com/components/webinstaller?component_version=2.0.0` (`content.windows.downloadLink`, now `content-system.gog.com/open_link/download?path=/open/galaxy/client/setup_galaxy_2.1.10.56.exe`, 342 MB, MD5 as published); that URL is also the fallback | Inno Setup `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART`, 17-27 s | `Program Files/GOG Galaxy/GalaxyClient.exe` | `GalaxyOverlay.exe` disabled (CrossOver 25's profile); `ProgramData/GOG.com/Galaxy/lock-files` emptied before a launch | **launcher opens but its window stays blank** ([screenshot](screenshots/store-gog-blank.png)); its log says the login page loaded |
| Battle.net | `downloader.battle.net/download/getInstaller?os=win&installer=Battle.net-Setup.exe` (302 to `…/installer/win/1.0.66/Battle.net-Setup.exe`, 4.9 MB) | `--lang=enUS --installpath=C:\Program Files (x86)\Battle.net`; hands-off, 45 s, no clicks | `Program Files (x86)/Battle.net/Battle.net Launcher.exe` | `systemsurvey.exe` disabled (CrossOver 25's profile) | **launcher opens "Battle.net Login" but shows only its spinner** ([screenshot](screenshots/store-battlenet-spinner.png)) |

Install flow (CLI `cross store install`, app Install…): download once (via `<name>.part`),
registry workarounds, run the installer with its output in a job log, wait. Most installers are
done when they exit (GOG's starts Galaxy for a moment, which quits again, so "running" must not
end the wait). Battle.net-Setup.exe exits after ~4 s and finishes from a copy of itself in
`C:\ProgramData\Battle.net\Setup\bna_2` with its own progress window (`installerHandsOff`):
its install is done when the launcher is installed and running (20 min limit). The app then
launches a store that is not running yet; Battle.net starts itself.

Quirks found (Wine 10 / CrossOver 25.1 lineage, winecx-full, D3DMetal):
- **Epic**: works as is. The MSI installs the 64-bit launcher under `Program Files` (not x86).
  Its CEF (Chrome 90, EpicWebHelper.exe) renders through D3DMetal.
- **GOG Galaxy 2.1.10** is Qt 6 + Qt WebEngine. Its in-process Chromium GPU path runs ANGLE on
  D3D11; Wine's d3dcompiler_47 fails Skia's shaders (`E5005: Function "isinf" is not defined`).
  With Microsoft's d3dcompiler_47.dll in system32 (what CrossOver's "Game Launcher
  Dependencies" fetch from github.com/mozilla/fxc2) the shader errors are gone, but the window
  still stays blank. Also tried without success: `QTWEBENGINE_CHROMIUM_FLAGS=--disable-gpu`
  (Galaxy ignores it; the env reaches the process), `--disable-gpu` as an argument,
  `QT_QUICK_BACKEND=software`, `QT_D3D_NO_FLIP=0`, `QSG_RHI_BACKEND=opengl` (crashes), and the
  bottle on wined3d (ANGLE then needs GLES 3, gets 2: "too few uniforms", white window). So the
  native DLL is not shipped. After a kill the next start finds its own lock file
  (`GalaxyClient.exe-galaxy-client.lock`), logs "Second client instance detected" and quits;
  `storeLaunch` empties the folder first (verified: kill, launch, window back).
- **Battle.net 2.53** (`Battle.net.exe` and its libcef.dll are 32-bit, so D3DMetal, which is
  x86_64 only, does not apply): ANGLE D3D11 on Wine's 32-bit wined3d fails ("No available
  renderers"), the GLES 2 fallback is refused, SwiftShader-Vulkan lacks `VK_KHR_win32_surface`,
  and a CEF child dies with a breakpoint (winedbg "Program Error" dialog). Setting
  `"HardwareAcceleration": "false"` and `"QtHardwareAcceleration": "false"` in
  `AppData/Roaming/Battle.net/Battle.net.config` moves CEF to `--use-gl=disabled
  --disable-gpu-compositing` but the login still does not appear, so it is not applied.
  Lutris installs Battle.net with DXVK; a 32-bit DXVK over MoltenVK would be the next thing to try.
- CrossOver 25's crossover.tie profiles (downloads/crossover/…/share/crossover/data/crossover.tie)
  for all three: a "Game Launcher Dependencies" component (core fonts, VC++ 2015-2022 x64,
  d3dcompiler_47 from mozilla/fxc2, Asian fonts, msync) plus the per-store overrides above.
  Epic's and GOG's installers bring their own VC++ runtimes; nothing else of the component
  was needed for what is verified here.

### Programs
`Programs.list(in:)`: every `.lnk` under `ProgramData/Microsoft/Windows/Start Menu/Programs`,
the user's `AppData/Roaming/Microsoft/Windows/Start Menu/Programs`, `users/Public/Desktop` and
the user's Desktop whose target is an existing .exe (no uninstallers, no store launchers:
Steam started without its flags would undo the shim), plus `programs.json` next to cross.json:

```json
{"programs": [{"name": "7zFM", "exe": "C:\\Program Files\\7-Zip\\7zFM.exe", "arguments": "", "source": "installed"}],
 "hidden": ["c:\\program files\\7-zip\\7zg.exe|"]}
```

(kept apart from cross.json so program edits and bottle settings never touch each other;
`source` is `installed` or `manual`; `hidden` = shortcuts removed from the list, the .lnk stays).
The `.lnk` parser (`ShellLink`, [MS-SHLLINK]) takes the target from LinkInfo's local base path
(+ common path suffix; Wine writes only that, no ID list), else from the environment-variable
block, and reads the arguments. NSIS counts a terminating NUL in the arguments string (Steam's
shortcut has `"\0"` as arguments), so strings are trimmed. Windows paths map to unix through
`dosdevices/<drive>:`; launching is `runExe` (cwd = the exe's folder), arguments split like a
Windows command line.

After an installer (`cross install`, Install a Program…), `Programs.recordInstall` compares a
snapshot taken before it ran: new shortcuts show up by themselves; when there is none, the
windowed (PE subsystem 2) exes it added up to four levels below Program Files / Program Files
(x86) are stored as `installed` entries (at most three, shallowest first, no uninstallers,
updaters, crash reporters, setup or service exes).

App: the Programs box beside Stores, with Launch and Remove per entry, **Install a Program…**
(an open panel for .exe/.msi in ~/Downloads; .msi runs as `msiexec /i`) and **Add a Program…**
(an exe inside the bottle's C:, then a small sheet for name and arguments). Files opened with
the app or dropped on the page: an .msi or an .exe whose name contains setup/install gets the
alert "Install <file>?" with Install / Just Run / Cancel ([screenshot](screenshots/install-prompt.png));
other .exe files run as before.

### CLI
```
cross store list [<bottle>]                 stores, notes, known issues; installed/running in <bottle>
cross store install <bottle> <store>        download (once), workarounds, silent install, wait
cross store launch  <bottle> <store> [args] steam = cross steam; others: workarounds, locks, exe
cross install <bottle> <installer.exe|.msi> [args]   then prints the programs it added
cross programs <bottle>                     list (name, source, exe, arguments)
cross programs <bottle> launch <name> [args] | add <exe> [--name N] [args] | remove <name>
```
`cross store install <bottle> steam` runs SteamSetup.exe /S and then the same first start the
app does (`bootstrapSteamWaiting`: steam.exe without -noverifyfiles until the webhelper is
there, -shutdown, wineserver -w), so the CLI no longer leaves a bootstrapper that hits
"Steam - Fatal Error" on `cross steam`. Installer and bootstrap output goes to
`~/Library/Logs/Gamify/<bottle>/`, like the app's jobs. `cross steam` is unchanged.

### Verified (2026-10-19/20, test bottles in the checkout's bottles/, winecx-full, 16 GB images, all deleted afterwards)
| Check | Command / action | Result |
|---|---|---|
| Epic, CLI | `cross store install gs-epic epic` (cache empty) | downloaded 264 MB in 3 s, installed in 28 s; `cross store launch`: updater, then "Sign in to Epic Games" ~1.5 min after the launch |
| GOG, CLI | `cross store install gs-gog gog` (cache empty) | URL from the remote config, 342 MB in 5 s, installed in 22 s, override in the registry; launch: window "GOG GALAXY" 25 s later, blank; log "Showing login form"; kill + launch: stale lock cleared, window back |
| Battle.net, CLI | `cross store install gs-bnet battlenet` | 4.9 MB, hands-off install 45 s, "Battle.net Login" with spinner; `cross store launch` after a kill: same window 10 s later |
| Steam, CLI | `cross store install gs-steam steam` | setup + client bootstrap + shutdown in 48 s; `cross store launch gs-steam steam` and later `cross steam gs-steam`: "Sign in to Steam" in 10 s, webhelper_real with `--disable-gpu --single-process` |
| Program, CLI | `cross install gs-prog downloads/programs/7z2301-x64.exe /S` (7-Zip 23.01 from www.7-zip.org) | 2 s, "new program: 7-Zip File Manager (shortcut)"; `cross programs gs-prog launch "7-Zip File Manager"` opened 7-Zip ([screenshot](screenshots/program-7zip.png)) |
| no-shortcut fallback | same install with both Start Menu folders made read-only | 7zFM and 7zG stored as `installed` (7z.exe, a console tool, skipped); `remove 7zG`, `add … --name "7-Zip at C:" 'C:\'` listed as `manual` |
| App, Steam | Install Steam in fresh `gs-app` | the unchanged chain steam-setup → steam-bootstrap → steam-shutdown → wineserver-w → steam, "Sign in to Steam" 61 s after the start |
| App, stores | Install… for Epic, GOG, Battle.net; Launch for Steam and Epic | Epic: epic-setup 26 s then launched, sign-in rendered; GOG: gog-setup 52 s then the `gog` launch job, Galaxy window; Battle.net: battlenet-setup, then running; the rows' dots and states followed (screenshot above) |
| App, programs | Install a Program (7-Zip, /S), Launch from the list, an opened `7z2301-setup.exe` | 7-Zip File Manager listed and launched; the Install / Just Run alert appeared |

The app actions were driven through the same AppModel calls the buttons make, from a temporary
launch hook in a test copy of the app (own bundle id), not committed: System Events sees no
windows of the app on this machine (no assistive access), so clicks could not be scripted. The
alert's buttons and the open panels were therefore not clicked; Install / Just Run call
`installProgram` / `runExe`, which were exercised directly. Signing in was not attempted
(no accounts), so nothing after a login (game installs from the stores) is verified.

## Steam check and licences (2026-10-20)

Background: games started through Steam in Gamify ran as a demo (Dishonored 2 earlier,
Split Fiction in its Friend's Pass mode now), and the user wanted to know whether games
get their ownership information from Steam under our Wine. Findings (evidence in NOTES.md,
2026-10-20): Split Fiction runs as the Friend's Pass because the account's only licence for
app 2001120 is the free Friend's Pass package; Steam's answers to games are correct under
Wine; but Launch Steam on an already running Steam zeroed `ActiveProcess\pid`, after which
games built with older Steam SDKs could not start their Steam session. That is fixed, the
check repairs a bottle that still has it, and Steam games started from Gamify go through
Steam.

### The probe (`src/steam-probe`)
`steam-probe.exe [--fix] [--dll <steam_api64.dll>] <appid>...` (mingw-w64, `make -C
src/steam-probe`), run from C:\ProgramData\Gamify\steam-probe with a steam_api64.dll
copied from an installed game (the newest one; the client ships none) and steam_appid.txt
= 480 (Spacewar, owned by every account). It prints one `key: value` line per fact:
`active process` (ActiveProcess pid vs the live steam.exe, found with Toolhelp32; `--fix`
writes the right pid), `steam running` (SteamAPI_IsSteamRunning), `init` (SteamAPI_Init,
else InitSafe, else InitFlat), `logged on`, `steamid`, `appid`, the current app's
subscribed / free weekend / family sharing / owner, then
`app <id> subscribed=<0|1> installed=<0|1> purchased=<unix time>` per appid
(BIsSubscribedApp, BIsAppInstalled, GetEarliestPurchaseUnixTime). Interfaces are found by
name: `SteamAPI_SteamApps_v*` and friends (SDK 1.48+), else the old `SteamApps()` export,
else `SteamClient()` + `SteamAPI_ISteamClient_GetISteam*` with the version string from the
dll's data (or the known versions, newest first). Exit 0 = Steam answered, 2 = dll not
loadable, 3 = init failed, 4 = no ISteamApps. Spacewar shows as "playing" for a second.

### CrossCore `Steam.check(in:runtime:fix:)`
- Client: running (steam.exe by libproc) and the newest connection_log state (online /
  connecting / offline with the reason / at the sign-in window), the account name from
  config/loginusers.vdf (matched to the log's `[U:1:n]`; never the password, the file has
  none), `WantsOfflineMode`, stuckReason.
- Steam Client Service: steamservice.exe running in the bottle, else whether its service
  key is in system.reg. Under our Wine it is installed on the first start and Steam starts
  it (seen running on 2026-10-20); it does not carry licences either way.
- Game check (only while Steam runs): the probe with every installed appid (+480) and
  `--fix`; a stale ActiveProcess pid is reported as repaired (or as a problem with
  `--no-fix`).
- Per installed app (appmanifest_*.acf of every library in libraryfolders.vdf): Steam's
  live answer when there is one (subscribed=0 = no licence: demo or nothing), otherwise
  and in addition the licence kinds from packageinfo.vdf: the packages of the account's
  licence list that contain the app, classified by billing type and `extended` flags:
  bought (anything not free), Friend's Pass (`freeplaytogether`), free weekend,
  free promotion, free to play (billing 12), free. A Friend's Pass app is subscribed=1 for
  the Steam API too, so only the package tells it apart.
- How to launch: from Steam's library, or from Gamify (Programs / Run .exe), which starts
  a Steam game through Steam.

`cross steam check <bottle> [--no-fix]` prints it as text; the app's Steam row has a
**Check…** button that opens a sheet with the same items (icons per level, Check Again,
Copy Report). In a packaged app the probe lives in `Contents/Resources/steam-probe.exe`
(the app layer: adding it to root/src would change runtime-version and force a DMG update).

### Steam games through Steam (`Runtime.programLaunch`)
Run .exe, a Programs row and `cross programs <b> launch` start an exe that lies inside a
library's `steamapps/common/<installdir>` (and gets no extra arguments) as `steam.exe
-noverifyfiles -no-cef-sandbox steam://rungameid/<appid>` (`Runtime.steam`), like the
library's Play button: Steam runs its launch steps (cloud sync, install scripts, overlay,
playtime) and hands the game its app id. Run .exe on Steam's own steam.exe gets the same
launch as Launch Steam (with its flags, so the shim stays). `cross run` stays raw.

### ActiveProcess fix
`Runtime.steam` resets `HKCU\Software\Valve\Steam\ActiveProcess\pid` (stale pids after an
unclean exit made Steam quit, 2026-10-17) and clears the htmlcache locks only when no
steam.exe runs in the bottle. Before, a second Launch, a Restart that found Steam already
back, or any `steam://` URL zeroed the pid of the running client, which writes it only at
start; old steam_api dlls (SteamAPI_IsSteamRunning reads that pid) then failed
SteamAPI_Init for the rest of the session.

### Verified (2026-10-20, the user's `Steam` bottle, installed 0.5 app's runtime)
- `cross steam check Steam` with Steam running: client online as the account, Steam Client
  Service running, game check ok, Split Fiction "only the free Friend's Pass licence",
  228980 fine; 1.4 s. Again after zeroing the pid with `reg add`: `--no-fix` reports the
  wrong pid, the default run repairs it (`reg query` shows steam.exe's pid again).
- `cross steam check steamtest` (checkout bottle, Steam not running): cache-only answers,
  Portal 2 and Worms W.M.D owned.
- `programLaunch` (scratch package calling CrossCore, nothing launched): SplitFiction.exe ->
  `steam.exe -noverifyfiles -no-cef-sandbox steam://rungameid/2001120` in the Steam dir;
  with an argument -> the exe directly; steam.exe -> `Runtime.steam`.
- The Check… sheet compiles and builds (`app/build.sh`); it was not clicked through on
  screen (the user's desktop was in use).

## Performance settings (2026-10-22)

Stage 1 of docs/perf-research.md: a per-bottle Performance layer (env vars + registry +
files) in CrossCore, the CLI and the app, and the DLSS -> MetalFX plumbing for the D3DMetal
3.0 we ship. No Wine rebuild; frame generation additionally needs the HAGS hack (stage 2,
CW HACK 24905, another session's work in src/patches).

### Design

- `BottleConfig.performance` (`cli/Sources/CrossCore/Performance.swift`,
  `PerformanceSettings`), stored as `"performance"` in cross.json. Every field has a
  default and `BottleConfig` now decodes missing keys with defaults, so older cross.json
  files (no `performance`, or only some fields) load unchanged; older apps ignore the key.
- Environment variables are applied in `Runtime.environment(for:base:)`. A variable the
  caller already sets (non-empty) wins over the setting, as WINEDEBUG always did;
  WINEESYNC/WINEMSYNC count as one choice (a caller that sets either keeps both as given).
  `WINECX_GRAPHICS` still overrides cross.json's graphics; D3DM_* variables are only set for
  D3DMetal bottles.
- Files and registry values: `Runtime.applyPerformance(to:force:)`. It runs at bottle
  create (after wineboot), on a change of metalfx/retina/graphics (`force`: write the
  registry values without looking), and before every launch (`runExe` and `steam`, which
  every launch path goes through). Before a launch it only checks: files exist, and the
  value is already in system.reg / user.reg (read as text, `Registry.value`); if so nothing
  runs, otherwise one `wine regedit` (about a second). The files can lag behind a running
  wineserver, which is why a settings change forces the write: found in testing, `retina on`
  then `retina off` within a few seconds skipped the second write because user.reg did not
  show the first one yet.
- nvngx naming: Apple ships `x86_64-windows/nvngx-on-metalfx.dll` and
  `x86_64-unix/nvngx-on-metalfx.so -> libd3dshared.dylib`; games load `nvngx.dll`.
  `Runtime.ensureNVNGXNames()` adds `x86_64-windows/nvngx.dll` (a copy) and
  `x86_64-unix/nvngx.so -> libd3dshared.dylib` (a symlink, like the other .so files; copies
  crash D3DMetal, docs/d3dmetal3.md) next to Apple's names. Idempotent; run at bottle create
  (before wineboot, which copies everything in WINEDLLPATH into system32, so new bottles get
  nvngx.dll by themselves) and by `applyPerformance`. A read-only D3DMetal tree only gets a
  warning. `scripts/package-app.sh` does the same in the bundle, so the packaged app ships
  both names (this changes the runtime digest, so the next release is a full DMG update).

### Mapping

| Setting (cross.json) | Default | Maps to | Notes |
|---|---|---|---|
| `sync`: `auto` \| `esync` \| `msync` | auto (= msync since 0.9; esync before) | `WINEESYNC=1` or `WINEMSYNC=1` (exactly one), from `SyncMode.effective` | msync = Mach semaphores + ulock waits, esync = a pipe pair per object polled with `poll()` (macOS has no eventfd). Measured on Dishonored 2 (2026-10-24, NOTES.md): esync kept 36-57% of the game's CPU samples inside ntdll's wait path and the game dropped frames; msync 18% and a steady 60 fps. CrossOver's macOS default is msync as well. Change only while nothing runs in the bottle (the wineserver keeps its mode; Steam games need Restart Steam). The block carries `"version": 2` since 0.9: a block without it (0.7/0.8 wrote every field, default esync) loads an explicit `esync` as `auto`, so existing bottles move to msync by themselves; `esync` written by 0.9 or later is a choice and stays. |
| `metalfx` | on | D3DMetal only: `D3DM_ENABLE_METALFX=1`, `D3DM_VENDOR_ID=0x10DE`; `system32\nvngx.dll` + `nvapi64.dll` (copied from `runtimes/d3dmetal/x86_64-windows` when missing); `HKLM\Software\NVIDIA Corporation\Global\NGXCore\FullPath = C:\windows\system32` (REG_SZ) | Off: the variables are not set; files and registry value stay. With the NVIDIA vendor id Streamline-based games accept the adapter (it still says "AMD Compatibility Mode"). |
| `avx` | off | `ROSETTA_ADVERTISE_AVX=1` | Without the XGETBV hack (stage 2, CW HACK 23427) a game that executes `xgetbv` after seeing AVX can still die. |
| `cpus` | absent (= all) | `WINENCPU=<n>` | Since 2026-11-06: the processors programs see (CW HACK 24711 in ntdll). See "CPU cores" below. |
| `x87`: `off` \| `sidecar` | off | `ROSETTA_X87_PATH=<runtimes/x87sidecar/x87sidecar>`, only on a runtime whose ntdll carries `src/patches/loader-rosetta-x87.patch` | Since 2026-11-06: every 32-bit process starts under x87sidecar, which replaces Rosetta's x87 emulation. See "x87 acceleration" below. |
| `raytracing` | default (absent) | `D3DM_SUPPORT_DXR=1` / `0` | D3DMetal only; absent = D3DMetal's default (on for M3 and later). |
| `maxFPS` | absent | `D3DM_MAX_FPS=<n>`; on a DXMT backend also `DXMT_CONFIG=d3d11.preferredMaxFrameRate=<n>` | D3DMetal, and (since 2026-11-06) the 32-bit DXMT path: DXMT paces the cap through Metal/CoreAnimation (even frame times, ~1 frame of added latency), best with an even divisor of 60 (30/20/15), since an odd cap beats against vsync and runs slower than set (Ori: a cap of 40 fell to 27 fps). |
| `hud` | off | `MTL_HUD_ENABLED=1` (off: `0`, as before) | Debugging mode sets `1` whatever this says (since 2026-11-06, "Debugging mode and log export"). |
| `retina` | off | `HKCU\Software\Wine\Mac Driver\RetinaMode = Y` / `N` (REG_SZ) | winemac.drv reads it at process start for the whole prefix (macdrv_main.c:415, "consistent for all processes in the prefix"): change it with nothing running. An absent value counts as off, so default bottles get no write. |
| `optionAlt` | on | `HKCU\Software\Wine\Mac Driver\LeftOptionIsAlt` + `RightOptionIsAlt = Y` / `N` | Since 2026-11-21. Wine's own default sends nothing for Option (`kVK_Option` has no vkey) and makes Command the Alt key; on: Option is Alt too (Wolfenstein II's lean is Left Alt). Read at process start, like RetinaMode. |
| `latinLayout` | on | `HKCU\Software\Wine\Mac Driver\ASCIIKeyboardLayout = Y` / `N` (src/patches/winemac-ascii-keyboard-layout.patch) | Since 2026-11-21. While the selected macOS layout is not ASCII-capable (Hebrew, Russian, Arabic, Greek...), Windows programs get the ASCII-capable one next to it (ABC/U.S.) for key mapping, ToUnicode and the HKL; AZERTY/QWERTZ stay. Wolfenstein II on Hebrew dropped its W/A/S/D/R bindings without it. Off: Hebrew etc. can be typed inside Windows programs. A runtime without the patch ignores the value. |
| `vendorID` | absent | `D3DM_VENDOR_ID=0x....` | Advanced override; absent = 0x10DE while metalfx is on, D3DMetal's own (0x1002) otherwise. |
| `screen`: `"<W>x<H>"` | absent (= the Mac's screen) | `WINEEMULATEDMODE=<W>x<H>` (src/patches/win32u-emulated-mode.patch), only on a runtime whose win32u.so names the variable (`Runtime.hasEmulatedMode`, `screenProblem`) | Since 2026-12-03. Programs see a screen of that size, the Mac's display keeps its mode, a full-screen window is stretched over the real screen. For a 16:9 Steam Link picture from an ultrawide monitor (docs/steam-link.md). The size is fixed by the first program of a wineserver's life: change it with nothing running. A size larger than the Mac's screen is ignored by win32u. |
| `bigPicture` | on | off: `steam.exe -nobigpicture` (`Runtime.steam(in:)`, every Steam launch) | Since 2026-12-03. Steam keeps its desktop window when a Steam Link client connects; Big Picture is slow under Wine and Rosetta. Applies the next time Steam starts. |

Shader cache: D3DMetal keeps `$(getconf DARWIN_USER_CACHE_DIR)d3dm/<exe name>/` (e.g.
`SplitFiction.exe/`, 874 MB on this Mac), one folder per executable name, shared by all
bottles and untouched by bottle move/delete. `ShaderCache` (Performance.swift) lists and
deletes these folders (by exe name, case-insensitive, never outside `d3dm/`).

### CLI

```
cross bottle show <name>                           runtime, graphics, disk, location, each performance setting and its effect
cross bottle set <name> sync auto|esync|msync      (auto = msync)
cross bottle set <name> metalfx on|off             (alias dlss)
cross bottle set <name> avx on|off
cross bottle set <name> cpus <n>|all               (aliases cpu, cores; 1 to this Mac's cores; since 2026-11-06)
cross bottle set <name> x87 sidecar|off            (also on/rosetta; since 2026-11-06)
cross bottle set <name> raytracing on|off|default  (alias dxr)
cross bottle set <name> maxfps <n>|off             (alias fps)
cross bottle set <name> hud on|off
cross bottle set <name> retina on|off
cross bottle set <name> optionalt on|off           (since 2026-11-21)
cross bottle set <name> latinlayout on|off         (since 2026-11-21)
cross bottle set <name> screen <W>x<H>|off         (since 2026-12-03; off, default or mac = the Mac's screen)
cross bottle set <name> bigpicture on|off          (since 2026-12-03; Steam only)
cross bottle set <name> vendor <hex>|default       (0x10DE, 10de or decimal)
cross cache clear <bottle> [<exe name>]            without an exe: list the cache folders with sizes,
                                                   marking the bottle's programs; with one: delete it
```

`set graphics|metalfx|retina|optionalt|latinlayout` also runs `applyPerformance` and prints what it changed;
`bottle create` prints it after wineboot.

### App

- Bottle page, below the Run .exe / Wine Configuration box: a **Performance** box
  (`PerformanceBox` in BottleView.swift) with Sync (Automatic/ESync/MSync), DLSS via MetalFX
  ("Games that offer DLSS get MetalFX upscaling and frame generation"; disabled for
  wined3d), Advertise AVX, Ray tracing (Default/On/Off), FPS cap (empty = off), CPU cores
  (since 2026-11-06), Fast x87 (32-bit) (since 2026-11-06), Metal HUD, Retina (High Resolution), Option key is Alt and English keyboard in games (since 2026-11-21), Screen (The Mac's, or the 16:9 sizes that fit this Mac's main screen as the bottle sees it: points, or pixels with Retina on; disabled on a runtime without the patch) and Steam Big Picture (disabled without Steam in the bottle) (since 2026-12-03), and the note that settings apply to
  programs started afterwards.
  Each change saves cross.json (`AppModel.setPerformance`); a metalfx/retina/optionAlt/latinLayout change, a switch
  to D3DMetal and a new bottle's finished wineboot run `applyPerformance` in the background.
- Programs box: a `…` menu per program with **Clear Shader Cache (size)…** (asks first; the
  item is disabled while D3DMetal has no cache for that exe). The cache list is refreshed
  with the store/program refresh every 3 s.

### Verified (2026-10-22, CROSS_BOTTLES in a scratch dir, winecx-full, graphics d3dmetal, runtimes from the checkout)

- `cross bottle create perf --runtime winecx-full --graphics d3dmetal --storage unlimited`
  (47 s): `runtimes/d3dmetal` got `x86_64-windows/nvngx.dll` (identical to
  nvngx-on-metalfx.dll) and `x86_64-unix/nvngx.so -> libd3dshared.dylib`; wineboot put
  `nvngx.dll` (and `nvapi64.dll`) into system32 by itself; system.reg has
  `[Software\\NVIDIA Corporation\\Global\\NGXCore]` `"FullPath"="C:\\windows\\system32"`;
  cross.json has the `performance` block with the defaults.
- `cross env perf` per setting: defaults -> `D3DM_ENABLE_METALFX=1 D3DM_VENDOR_ID=0x10DE
  MTL_HUD_ENABLED=0 WINEESYNC=1`; sync msync -> `WINEMSYNC=1` and no WINEESYNC; avx ->
  `ROSETTA_ADVERTISE_AVX=1`; raytracing off -> `D3DM_SUPPORT_DXR=0`; maxfps 60 ->
  `D3DM_MAX_FPS=60`; hud -> `MTL_HUD_ENABLED=1`; vendor 0x1234 with metalfx off ->
  `D3DM_VENDOR_ID=0x1234` and no D3DM_ENABLE_METALFX; graphics wined3d -> no D3DM_*
  variables. Caller overrides: `WINEESYNC=1 MTL_HUD_ENABLED=0 D3DM_MAX_FPS=30 cross env`
  on an msync/HUD/60 fps bottle prints exactly those values (and no WINEMSYNC);
  `WINEMSYNC=1` on an esync bottle prints WINEMSYNC=1 only.
- `cross cmd perf /c reg query ...`: `RetinaMode REG_SZ N` after `retina off`, `Y` after
  `retina on`; `NGXCore FullPath REG_SZ C:\windows\system32`.
- `src/d3dtest/d3d11test.exe` (`make -C src/d3dtest`): metalfx on -> `AMD Compatibility
  Mode (vendor 0x10de device 0x66af)`, metalfx off -> `vendor 0x1002`.
- msync bottle: `WINEDEBUG=+msync cross cmd perf /c ver` prints "msync: up and running" and
  `Microsoft Windows 10.0.19043`; d3d11test runs (vendor 0x10de) under msync.
- Pre-launch repair: with `system32\nvngx.dll` deleted, `cross run perf d3d11test.exe`
  copied it back and ran; the next launch did nothing extra.
- Old/partial cross.json: a file with only runtime + graphics shows every default; one with
  `{"runtime":"winecx","performance":{"sync":"msync","maxFPS":90}}` loads (graphics
  d3dmetal, msync, 90 fps) and is written back complete by the next `set`.
- `cross cache clear perf` lists the 14 cache folders (SplitFiction.exe 874.2 MB); `cross cache
  clear perf D3D11TEST.EXE` deleted `d3d11test.exe/` (266 KB); a second call and `../foo`
  fail with "no shader cache for ...".
- The app builds (`app/build.sh`) and started on the scratch bottles folder, but the
  Performance box and Clear Shader Cache… were **not clicked through on screen** (screen
  access to the app was declined). The app writes through the same `saveConfig` /
  `applyPerformance` paths as the CLI checks above.
- **Not verified: DLSS through MetalFX itself.** No DLSS game is installed in a bottle on
  this Mac (Split Fiction, the natural test, was in bottle `cx`, not on disk; only its
  shader cache is). Expected check: turn DLSS on in the game with the Metal HUD on; the HUD
  shows MetalFX. Frame generation also needs macOS 26+ and the stage 2 Wine patch.

## Graphics backends: DXVK and DXMT (2026-10-22)

Four backends per bottle (`graphics` in cross.json, `cross bottle set <name> graphics
<d3dmetal|wined3d|dxvk|dxmt>`, the segmented picker on the bottle page and in New Bottle):

| Backend | Covers | Folder | Notes |
|---|---|---|---|
| `d3dmetal` (default) | DX11/DX12, 64-bit; since 0.10 32-bit DX10/11 go to DXMT and DX9 to wined3d by default (`graphics32`/`graphics9`, "32-bit DirectX and DirectX 9 games" below) | `runtimes/d3dmetal` | DLSS -> MetalFX (Performance settings) |
| `wined3d` | Wine's own d3d9/d3d10*/d3d11/d3d12/dxgi (Vulkan renderer over MoltenVK on winecx-full, FL 9_3) | `<runtime>/lib/wined3d` | |
| `dxvk` | DX9/10/11, 32- and 64-bit, over MoltenVK | `runtimes/dxvk` | winecx-full bottles only (refused on winecx: "DXVK needs Vulkan") |
| `dxmt` | DX10/11, 32- and 64-bit, directly on Metal | `runtimes/dxmt` | `metalfx` on -> `DXMT_ENABLE_NVEXT=1` (DLSS -> MetalFX temporal scaler, 64-bit) |

Build and background: docs/dxmt-dxvk.md (`scripts/build-dxvk.sh`, `scripts/build-dxmt.sh`).

### Runtime layout
ntdll searches `<runtime>/lib/wine` before any WINEDLLPATH entry, so the build scripts move
Wine's `d3d9 d3d10 d3d10_1 d3d10core d3d11 d3d12 dxgi` of **both** PE arches to
`<runtime>/lib/wined3d` (before 2026-10-22: x86_64 only, no d3d9). Every backend then gets
`WINEDLLPATH=<backend>:<runtime>/lib/wined3d:<runtime>/lib/wine` (wined3d: the last two), with
`lib/wined3d` as the fallback for what the backend lacks. The live `runtimes/winecx*` were
changed with the same `mv`; `scripts/winecx-env.sh` mirrors the layout.

### CrossCore (`Backends.swift`)
- `Runtime.dxvkHome` / `dxmtHome` (`runtimes/dxvk`, `runtimes/dxmt`, also under the bundled
  app's root; `scripts/package-app.sh` ships them when built), `hasMoltenVK`,
  `availableGraphics`, `checkGraphics(_:)` (called by `environment(for:)`, `createBottle`,
  `cross bottle set graphics`): a backend that is not built, or DXVK without MoltenVK, is an error.
- `environment(for:)`: the WINEDLLPATH above; `CX_APPLEGPTK_LIBD3DSHARED_PATH` only for
  d3dmetal; DXVK: `DXVK_CONFIG_FILE=runtimes/dxvk/dxvk.conf`, `DXVK_STATE_CACHE_PATH` and
  `DXVK_LOG_PATH` = `<prefix>/cache/dxvk` (otherwise they land next to the game's .exe),
  `WINEDLLOVERRIDES` gets `vulkan-1=b` (an app's own Vulkan loader, e.g. Battle.net's,
  recurses through DXVK's dxgi); DXMT: `DXMT_CONFIG_FILE=runtimes/dxmt/dxmt.conf` and, with
  `metalfx` on, `DXMT_ENABLE_NVEXT=1` (from `PerformanceSettings.environment`).
- `prepareBackend` (run by `applyPerformance`: create, settings change, before every launch):
  DXMT needs `winemetal.dll` in `system32` and `syswow64` (Wine loads a builtin only when its
  file exists in the prefix; plus `nvapi64.dll`/`nvngx.dll` from DXMT with metalfx on); DXVK
  gets its `cache/dxvk` folder.

### Verified (2026-10-22, scratch bottle `bk` on winecx-full, CROSS_BOTTLES in a scratch dir)
`cross bottle set bk graphics <g>` then `d3d11test.exe` (64-bit), `d3d11test32.exe`, `d3d9test.exe`:

| | d3dmetal | dxvk | dxmt | wined3d |
|---|---|---|---|---|
| d3d11 64-bit | AMD Compatibility Mode, vendor 0x10de, FL 11_0 | Apple M4 Max, FL 11_0 | Apple M4 Max, vendor 0x10de (NVEXT), FL 11_0 (max 11_1) | Apple M4 Max, FL 9_3 |
| d3d11 32-bit | wined3d fallback, FL 9_3 | FL 11_0 | FL 11_0 | FL 9_3 |
| d3d9 32-bit | wined3d fallback | DXVK, triangle drawn | wined3d fallback | wined3d |

`cross env bk` shows the variables of the table above per backend; `bottle set` printed
"created cache/dxvk" and "copied winemetal.dll into system32/syswow64 (DXMT)" once;
`cross bottle create bk2 --runtime winecx --graphics dxvk` is refused with the MoltenVK message.
The app builds; its picker and New Bottle sheet list all four. Not tested: real games on
DXVK/DXMT (a clear-only test cannot rank the backends; all sit at the display's refresh cap).

## Hover help (2026-10-23)

Tooltips are SwiftUI `.help` modifiers; every text lives in `app/Sources/CrossApp/HelpText.swift` (`enum HelpText`,
one constant or function per text, grouped by view as below). *Italics* stand for a value filled in at run time.

### BottleView.swift: header

| Control | Help text |
|---|---|
| Graphics picker | Which translation layer draws the game. D3DMetal (default) handles 64-bit DirectX 11 and 12 games; 32-bit and DirectX 9 games go to the two choices below. wined3d is Wine's own, slower renderer. DXVK and DXMT are alternatives for DirectX 9/10/11 games that misbehave on D3DMetal (DXVK needs the winecx-full runtime). Applies to programs started afterwards; for Steam games, restart Steam. |
| 32-bit games picker (D3DMetal bottle) | Who draws 32-bit DirectX 10 and 11 games, which D3DMetal cannot run (it is 64-bit only). DXMT (default) draws them directly on Metal. DXVK goes through Vulkan and needs the winecx-full runtime. wined3d is Wine's own, much slower renderer. Applies to programs started afterwards; for Steam games, restart Steam. |
| DirectX 9 games picker (D3DMetal bottle) | Who draws DirectX 9 games, which D3DMetal does not support at all (32- and 64-bit). wined3d (default) is Wine's own renderer. DXVK draws them through Vulkan on Metal instead; try it when a DirectX 9 game runs badly, though some effects can be missing. It needs the winecx-full runtime. Applies to programs started afterwards; for Steam games, restart Steam. |
| 32-bit games / DirectX 9 games pickers (disabled, other backend) | Only for D3DMetal bottles: the other graphics choices draw 32-bit and DirectX 9 games themselves. |
| Show C: | Opens this bottle's C: drive in Finder, where its programs and save files live. |

### BottleView.swift: actions box

| Control | Help text |
|---|---|
| Run .exe… | Picks a Windows program or installer and runs it in this bottle (⌘O). A game bought on Steam starts through Steam. |
| arguments field | Extra command-line options for the program you run with Run .exe…, for example -windowed. Leave it empty unless a game's guide tells you to add one. |
| Kill Bottle | Force-quits every Windows program in this bottle, including Steam. The way out of a stuck game. Unsaved progress is lost. |
| Wine Configuration | Opens Wine's settings for this bottle: the Windows version it pretends to be, drives and per-program overrides. Rarely needed. |
| Command Prompt | Opens a Windows command window inside this bottle, for typing commands as you would on a PC. |
| Explorer | Opens a Windows-style file browser for this bottle's drives. |
| cmd /c field | One Windows command to run in this bottle, for example ver or ipconfig. Its output appears in the log below. |
| Run (command) | Runs the command on the left in this bottle; the output appears in the log below. |

### BottleView.swift: disk row

| Control | Help text |
|---|---|
| Disk bar and "x of y used" text (image bottle) | How much of this bottle's own disk is in use. Windows sees C: as a drive of this size; Change… resizes it. |
| "Folder, no size limit" text (folder bottle) | This bottle is a plain folder on the Mac's disk and grows as needed. Move to a Disk Image… gives it a fixed size instead. |
| "on X" / "in the bottles folder" text | Where this bottle's files are kept:<br>*the folder's path* |
| Move to… menu | Moves this bottle to another folder or drive, e.g. an external SSD, or back to the bottles folder. It is copied and checked before the original is removed, so nothing is lost. Close its programs first. |
| Move to… > Choose a Folder… | Picks the folder or drive to move this bottle to. It then runs from there while the drive is connected. |
| Move to… > The Bottles Folder | Moves the bottle back to Gamify's bottles folder on this Mac. |
| Move to… > Eject | Unmounts this bottle's disk image so the drive can be ejected safely. Click Mount on the bottle's page to use it again. |
| Change… (image bottle) | Changes how much space this bottle may take. Windows sees C: as a drive of that size. Close its programs first. |
| Move to a Disk Image… (folder bottle) | Puts this bottle into its own disk image with a size limit you choose, like a virtual drive. The image only takes the space actually used. |

### BottleView.swift: unavailable box

| Control | Help text |
|---|---|
| Mount | Mounts this bottle's disk image again so it can be used. |
| Try Again | Checks again whether the bottle's drive or disk image is available now. |
| Remove from List | Takes the bottle off the list. Its files stay on the drive; Find Bottles… can add it back later. |

### BottleView.swift: stores box

| Control | Help text |
|---|---|
| Steam status (dot, "Steam", status text) | Whether Steam is installed in this bottle, running and signed in. Checked every few seconds. |
| Install Steam | Downloads Steam's official installer (once) and installs Steam in this bottle. Steam then starts once to download its client, about 1.7 GB; a black window during that is normal. |
| Setting up… | Steam is downloading its client and will restart once by itself. This takes a few minutes; the log below shows the progress. |
| Restarting… | Steam is being closed and started again. Takes up to half a minute. |
| Launch (Steam) | Starts Steam in this bottle. If Steam is already running but stuck, Gamify offers to restart it first. |
| ↻ Restart, and Restart Steam on the stuck row | Quits Steam and starts it again cleanly. Use it when Steam shows "No connection", hangs, or a game will not start. Also needed after changing Graphics or Performance settings, so Steam games pick them up. Nothing is lost. |
| Check… | Asks Steam whether it is signed in and whether your games get their licences from it, and lists each installed game's licence (bought, Friend's Pass, free weekend…). Use it when a game runs as a demo or trial. |
| Other store status (dot, name, status text) | Whether *store* is installed in this bottle and running right now. |
| Known issue ⚠ icon | Known issue: *the store's known issue* |
| Launch (other store) | Starts *store* in this bottle. On its first start a store may update itself and restart once. |
| Install… (other store) | Downloads *store*'s official installer (once, kept in Gamify's Downloads folder) and installs it in this bottle. You are asked first. |

### BottleView.swift: processes box (JobRow)

| Control | Help text |
|---|---|
| A row in the list | Click to show this program's log below. |
| Stop | Asks this program to quit. If it does not, Kill Bottle ends everything in the bottle. |
| Log icon | Shows this program's log file in Finder. Attach it when asking for help. |

### BottleView.swift: performance box

| Control | Help text |
|---|---|
| Sync picker | How Windows programs wait for each other. Automatic uses MSync, the fast native macOS way, which keeps games smoother (Dishonored 2 dropped frames on ESync and not on MSync). Pick ESync only if a program misbehaves on MSync, and change this only while nothing runs in this bottle; for Steam games, restart Steam afterwards. |
| DLSS via MetalFX (D3DMetal bottle) | Games that offer DLSS in their settings get Apple's MetalFX upscaling instead, and frame generation on macOS 26 or newer. Leave it on unless a game shows a graphics-driver warning. For Steam games, restart Steam after changing it. |
| DLSS via MetalFX (disabled, other backend) | DLSS via MetalFX needs the D3DMetal graphics backend. Pick D3DMetal above to use it. |
| Advertise AVX | Tells games this Mac supports AVX, a set of CPU instructions some newer games require. Turn it on only if a game refuses to start with a message about AVX or an unsupported CPU. |
| Ray tracing picker | Lets DirectX 12 games use ray tracing (realistic lighting and reflections) through D3DMetal. Default: on with an M3 chip or newer. Set it Off when a game turns ray tracing on by itself and runs slowly. |
| FPS cap | Limits the frame rate, for example 60. Steadier, cooler and quieter, and a good match for frame generation. For 32-bit DirectX games on DXMT it hands pacing to Metal (even frame times for ~1 frame of input lag). Use an even divisor of 60 (30, 20, 15); an odd value like 40 or 50 beats against vsync and runs slower than the number you set. A cap only helps a game that already drops below it. Leave it empty for no limit. |
| CPU cores picker | How many processor cores Windows programs in this bottle see. Engines like Unity 5 spawn one busy-waiting worker thread per core; under Rosetta each spins near 90% during play, so on Apple Silicon the game stutters, heats up and crackles when it sees every core (Ori and the Blind Forest Definitive Edition burns about 13 cores uncapped, one at a low setting). Set a low number such as 3; more cores do not raise the frame rate, they only add spinning threads. Leave it on All for everything else. Applies to programs started afterwards; for Steam games, restart Steam. |
| Fast x87 (32-bit) | Speeds up old 32-bit games that do their math the 1990s way (x87), such as Unity 5 games like Ori and the Blind Forest Definitive Edition: the Mac's Intel translator handles that math very slowly, which shows up as stutter and menus that hang for a moment. With this on, 32-bit programs start through x87sidecar, a free add-on that translates that math much faster. Results can differ in the last digits; if a game crashes or misbehaves, turn it off. 64-bit games are not affected. Applies to programs started afterwards; for Steam games, restart Steam. |
| Fast x87 (32-bit) (disabled, old runtime) | Needs a newer Gamify runtime. Download the full Gamify installer (the disk image) to get it. |
| Metal HUD | Shows Apple's performance overlay in the game window: frame rate, GPU time and whether MetalFX is active. Useful while tuning, off for playing. Debugging mode shows it too. |
| Retina (High Resolution) | Renders at the display's full resolution. Sharper, but roughly four times the pixels, so lower frame rates. Off scales a half-resolution image up, which is what most games want. Change it only while nothing runs in this bottle. |

### BottleView.swift: GameFixesRow (under the performance box, only with a fix for an installed game or own variables)

| Control | Help text |
|---|---|
| Game fixes line | Fixes Gamify applies by itself to these games: a few settings only that game gets, so the rest of the bottle is not affected. Nothing to turn on; play the game from Steam as usual. Gamify puts them in place whenever it starts Steam or a program in this bottle. Where a fix needs Steam Input, Gamify turns it on for that game in Steam's settings when it starts Steam, unless you already chose a setting there. (Then each game and its variables, and "Steam Input on" where it applies.) |
| Game fixes line (old runtime) | This bottle's runtime is older than these fixes: games Steam starts do not get them yet. Download the full Gamify installer (the disk image) to get the newer runtime. |

### BottleView.swift: StorageSizeField (New Bottle and StorageSheet)

| Control | Help text |
|---|---|
| Size slider, field and stepper | The size Windows sees for this bottle's C: drive, in GB. The disk image only takes the space actually used, so a generous size costs nothing until it is filled. |

### BottleView.swift: StorageSheet

| Control | Help text |
|---|---|
| Resize | Applies the new size. Takes a few seconds; programs in the bottle must be closed. |
| Move | Copies the bottle into a new disk image of this size and removes the folder once the copy is verified. |
| Move to a Folder (no size limit) | Turns the bottle back into a plain folder that can grow as large as the Mac's disk allows. Folder bottles cannot live on exFAT drives. |

### CrossApp.swift: ContentView

| Control | Help text |
|---|---|
| New Bottle (+) toolbar button | Creates a new bottle: a separate Windows installation with its own C: drive, settings and programs. |
| Find Bottles… | Searches connected drives, or a folder you choose, for bottles that are not in the list, e.g. one made on another Mac. |
| Sidebar menu: Show in Finder | Opens the bottle's folder in Finder. |
| Sidebar menu: Eject | Unmounts this bottle's disk image so its drive can be ejected safely. Click Mount on the bottle's page to use it again. |
| Sidebar menu: Remove from List… | Takes the bottle off the list but keeps its files. Find Bottles… adds it back. |
| Sidebar menu: Delete Bottle… | Deletes the bottle with everything installed in it. Cannot be undone. |

### CrossApp.swift: BottleRow

| Control | Help text |
|---|---|
| Subtitle (usable bottle; none for a missing, ejected or broken one) | Wine build · graphics backend · size of its own disk · where it is kept. |

### CrossApp.swift: FoundBottlesBanner

| Control | Help text |
|---|---|
| Review… | Shows the bottles found on the drive so you can add them to the list. |
| Dismiss | Hides this notice. Find Bottles… below finds them again later. |

### CrossApp.swift: NewBottleSheet

| Control | Help text |
|---|---|
| Name field | The bottle's name, also the name of its folder. Cannot start with a dot or contain a slash. |
| Runtime picker (more than one runtime) | Which Wine build the bottle uses. winecx-full adds video playback, SDL2 and Vulkan support (needed for DXVK); winecx is the plain build. Cannot be changed later. |
| Graphics | Which translation layer draws the game. D3DMetal (default) handles 64-bit DirectX 11 and 12 games; 32-bit DirectX 10/11 games go to DXMT (changeable on the bottle page, like DirectX 9). wined3d is Wine's own, slower renderer. DXVK and DXMT are alternatives for DirectX 9/10/11 games that misbehave on D3DMetal (DXVK needs the winecx-full runtime). You can change this later on the bottle page. |
| Location picker | Where the bottle's files are kept: Gamify's bottles folder on this Mac, or a folder you choose, e.g. on an external drive. |
| Choose… (location) | Picks a folder, e.g. on an external SSD, to keep the bottle there. It runs from there while the drive is connected. |
| Disk | Its own disk: a virtual disk of a fixed size, so the bottle can never take more; the image only takes the space actually used. Unlimited: a plain folder that grows as needed (not possible on exFAT drives). |
| Create | Creates the bottle and sets up its C: drive (about 40 seconds). |

### SettingsView.swift: GeneralTab

| Control | Help text |
|---|---|
| Show Tutorial Again | Opens the first-run introduction again (bottles, Steam, running games). |
| Show on Next Launch | Makes the tutorial open again the next time Gamify starts. |

### Updates.swift: UpdateSettingsSection (Settings > General > Updates)

| Control | Help text |
|---|---|
| Check for updates on launch | Looks for a new Gamify version each time the app starts. Only a small version file is fetched; nothing about you or your Mac is sent. |
| Install updates automatically | Downloads and installs a new version by itself when one is found, then restarts Gamify. An update that replaces the Wine runtime is skipped while a game or Steam is running; quit them and check again. |
| Check Now | Looks for a new version right now. |
| Runtime | The version of the Wine runtime bundled with Gamify. "not versioned" means Gamify runs from a source checkout. |

### SettingsView.swift: EnvironmentTab

| Control | Help text |
|---|---|
| Bottle picker | The bottle whose environment to show. |
| only variables Gamify sets | Shows only the settings Gamify adds for this bottle, not everything the Mac passes on to programs. |
| export format (--export) | Formats the list so it can be pasted into Terminal to run the bottle by hand (each line starts with export). |
| Copy | Copies the list to the clipboard, e.g. to attach to a bug report. |

### SettingsView.swift: PathsTab

| Control | Help text |
|---|---|
| Reveal arrow in every path row | Show in Finder |
| Bottles folder > Choose… | Picks a different folder for all bottles, e.g. on a bigger drive. Bottles in the old folder are not listed until you move them there or reset this. |
| Reset to Default | Goes back to Gamify's standard bottles folder. |
| Available (runtimes) | The Wine builds that come with Gamify. Each bottle uses one of them. |
| D3DMetal row | Apple's layer that turns DirectX 11 and 12 into Metal; the default graphics backend. |
| wined3d row | Wine's own DirectX renderer, the fallback graphics backend. |
| DXVK row | Graphics backend for DirectX 9/10/11 over Vulkan; an alternative when a game misbehaves on D3DMetal. |
| DXMT row | Graphics backend for DirectX 10/11 directly on Metal; an alternative when a game misbehaves on D3DMetal. |
| Webhelper shim row | A small helper that lets Steam's store and library pages render under Wine. |
| Rosetta 2 | Apple's translator that runs Intel programs on Apple Silicon. Windows games need it. |
| Root override field, its Choose… and Apply (source checkout only) | For developers: where the Gamify source checkout is. Leave it empty. |

### ProgramsView.swift

| Control | Help text |
|---|---|
| Install a Program… | Runs a Windows installer (.exe or .msi) in this bottle, as on a PC. The programs it installs appear in this list afterwards. |
| Add a Program… | Adds a program that is already inside this bottle's C: drive to this list, so you can launch it from here. |
| Program path caption | *the program's exe*, plus a line "Shortcut: *the .lnk*" for a program from a shortcut |
| Launch | Runs this program in the bottle. A Steam game starts through Steam, so Steam counts the licence and playtime. |
| … menu | More options. Clear Shader Cache… deletes the graphics shaders compiled for this program; try it when a game stops starting or shows glitches after an update. |
| Clear Shader Cache (size)… / No Shader Cache Yet | Deletes the shaders D3DMetal compiled for this program. The next start compiles them again (a slower first start, some stutter). Apple recommends this when a game no longer starts after an update. |
| Remove (minus), program from a shortcut | Remove from this list (the shortcut and the program stay in the bottle) |
| Remove (minus), program added by hand | Remove from this list (the program stays in the bottle) |
| Add sheet: Name field | The name shown in the Programs list. |
| Add sheet: Arguments field | Extra command-line options passed to the program every time it is launched from here. Usually empty. |
| Add sheet: Add | Adds the program to the list. |

### SteamCheckView.swift

| Control | Help text |
|---|---|
| Copy Report | Copies the whole report as text, to paste into a message when asking for help. |
| Check Again | Runs the check again, e.g. after signing in to Steam. |

### FindBottlesView.swift

| Control | Help text |
|---|---|
| Search Drives Again | Searches every connected drive again, e.g. after plugging one in. |
| Search a Folder… | Searches one folder you choose, e.g. a network share or a specific place on a drive. |
| Name field (per found bottle) | The name the bottle gets in the list. Change it if the name is already taken. |
| Add | Why the name cannot be used (e.g. "A bottle with this name exists"), otherwise: Adds this bottle to the list. It stays where it is and runs from there. |
| "listed as 'x'" text | This bottle is already in the list under this name. |

### TutorialView.swift

| Control | Help text |
|---|---|
| Skip Tutorial | Closes the tutorial. Help > Gamify Tutorial opens it again any time. |
| Back | Goes to the previous step. |
| Next | Goes to the next step. |
| Finish | Closes the tutorial. Help > Gamify Tutorial opens it again any time. |
| Install Rosetta 2… | Runs Apple's installer for Rosetta 2. macOS asks for your password; the download is about 300 MB. |
| Copy (command) | Copies the Terminal command to the clipboard. |
| Check Again (Rosetta) | Checks whether Rosetta 2 is installed now. |
| Bottle picker | The bottle the next steps use for Steam and games. |
| Name field | The new bottle's name. Cannot start with a dot or contain a slash. |
| Create Bottle | Creates the bottle with the standard settings (D3DMetal, its own disk). About 40 seconds. |
| Install Steam | Downloads Steam's official installer and sets Steam up in this bottle; takes a few minutes. Sign in when Steam's window appears. |
| Launch Steam | Starts Steam in this bottle. |
| Reveal arrow in the location rows | Show in Finder |
| Open Settings | Opens Gamify's settings: folders, updates and this tutorial. |

### Updates.swift: UpdateBanner (the toolbar's update pull-down since 0.9.1, docs/updates.md)

| Control | Help text |
|---|---|
| The pull-down button itself | Its state and the full text ("Gamify 0.9.1 available. Gamify 0.9.1 is available (2.5 MB). You have 0.9. Downloads 2.5 MB, installs and restarts Gamify. …"). |
| Release Notes | Opens what changed in this version in your browser. |
| Later | Hides the notice. Gamify offers the update again on the next launch. |
| Install Now | Downloads the update, installs it and restarts Gamify. Your bottles and games stay as they are. |
| Cancel (downloading) | Stops the download. The update is offered again later. |

## Debugging mode and log export (2026-10-23)
Why: a user reported a game freezing on another Mac (Order of the Sinking Star on a MacBook Pro
with 0.7) and we had no way to get diagnostics from them. Two pieces: a per-bottle **Debugging
mode** that makes programs log more, and **Export Logs…**, one zip with everything we need,
each folder with a README.txt that says what is in it and why. Code: CrossCore `Debug.swift`,
`cross debug`, app `DebugView.swift` (one line in BottleView, below Performance).

### Debugging mode (`BottleConfig.debug`, cross.json `"debug": true`, default off)
`Runtime.environment(for:)` then sets, each only where the caller's environment has no
non-empty value (the caller wins, as for every other variable):
- `WINEDEBUG=+timestamp,+pid,err+all,fixme+all,warn+seh,warn+module,+loaddll` instead of `-all`:
  Wine's default err+fixme output, exception and module-load warnings, every DLL load with
  native/builtin (which d3d11/dxgi/nvngx a game really got), and a `<seconds>:<pid>:<tid>:`
  prefix on every line, so a freeze shows as the point where output stops. `+seh` (trace) is
  left out on purpose: it dumps registers for every exception and floods games that use
  exceptions for control flow. Crashes are printed anyway ("wine: Unhandled page fault …
  starting debugger…" is a MESSAGE, independent of WINEDEBUG).
- `MTL_HUD_ENABLED=1` + `MTL_HUD_LOG_ENABLED=1`: Apple's libMTLHud logs one NSLog line per
  second (`metal-HUD: <frame counter>,<mem>,<mem>,<present ms>,<gpu ms>,…` for every frame of
  that second) to stderr, i.e. into the launch log, and to the unified log (subsystem libMTLHud,
  process `wine`). About 1-2 KB per second at 60 fps. It only logs while the HUD itself is
  enabled, so the Metal HUD is on screen while debugging mode is on, whatever the bottle's `hud`
  setting says (debugging mode is applied after the performance settings and replaces their
  `MTL_HUD_ENABLED=0`). Until 2026-11-06 debugging mode set only `MTL_HUD_LOG_ENABLED=1`, which
  wrote nothing unless `hud` was on (found with d3d11test on macOS 27.2; the 2026-10-23 note below
  saw no lines from d3dtest even with the HUD on, and Split Fiction lines without it, neither of
  which reproduced or is explained).
DXVK, DXMT and MoltenVK already log at `info` by default (DXVK's log goes to
`<prefix>/cache/dxvk`), so nothing is added for them. Like the Performance settings it applies
to programs started afterwards; a game started by Steam inherits Steam's environment, so Steam
has to be restarted (Restart Steam). `cross bottle show` prints the line `debugging on (…)`.
Every launch keeps its stdout/stderr in `~/Library/Logs/Gamify/<bottle>/<stamp>-<label>.log` as
before (`cross run` prints to the terminal; the app and `cross install` write those files).

### The zip (`Debug.export`)
`Gamify-logs-<bottle>-<yyyyMMdd-HHmm>.zip` holds one folder of the same name with a README.txt
(when, which bottle, what each folder is, a privacy note: paths with the macOS user name, game
names and the Steam account name appear; nothing is stripped) and:

| folder | contents |
|---|---|
| `samples/` | collected **first**, so a frozen game is caught before the slow steps: the bottle's processes (libproc cwd scan + `ps` CPU/mem/state/elapsed) and, when a game runs, `sample <pid> 5` of the newest non-Wine process (steam.exe only when nothing else runs) and of the bottle's wineserver (found by its cwd `…/server-<dev>-<ino>` of the prefix), at the same time |
| `gamify/` | `version.txt` (app version + build from the running app's Info.plist, or the bundle around a packaged root / app/Info.plist in a checkout; `runtime-version`; git commit in a checkout; `wine --version`), `cross.json`, `programs.json`, `bottle-show.txt` (`cross bottle show`), `env.txt` (`cross env`, the environment of the process that exported), `programs.txt` (`cross programs`), `steam-games.txt` + `steam-check.txt` (`Steam.check(fix: false)`, only with Steam installed), `d3dmetal-files.txt` (x86_64-unix/-windows with symlink targets: the .so files must be symlinks) |
| `system/` | `sw_vers`, `sysctl` (chip, model, memory, cores), `system_profiler SPDisplaysDataType`, `df -h` of home/bottle/Gamify, Rosetta (probe + pkgutil), `pmset -g`, `pmset -g therm`, `memory_pressure -Q`, `top -l 1` (top 25 by CPU) |
| `logs/` | Gamify's launch logs of the bottle from the last N hours (newest 20), the 3 newest wineserver logs; Sample Running Game results land here too |
| `crash-reports/` | `.ips/.crash/.hang/.spin/.diag` from `~/Library/Logs/DiagnosticReports` (+ `Retired`) of the last N hours named wine*, wineloader, wineserver, steam*, gamify/crossapp/cross-, or after an exe of the Programs list, a running bottle process or a Steam game (exes 3 levels deep); `ExcUserFault_<name>` counts, the Mac Steam client (`steam_osx`) does not |
| `system-log/` | one `log show --last <N*60>m --style compact --predicate 'process BEGINSWITH "wine" OR category == "D3DMetal" OR (process == "kernel" AND (eventMessage CONTAINS[c] "gpu" OR eventMessage CONTAINS "AGX"))'`, split while streaming into `d3dmetal.txt`, `metal-hud.txt`, `gpu-kernel.txt`, `wine.txt` (Core Audio/App Intents/text-input noise dropped and counted), newest 20000 lines each |
| `game-logs/` | for every Programs entry (the exe's folder, one up from bin/Binaries/Win64) and every installed Steam game folder, plus the Windows user's `AppData/Local`, `LocalLow`, `Roaming`, `Documents/My Games`, `Documents` and Steam's `logs/`: `*.log`, and `*.txt`/`*.json` inside a `log`/`logs` folder, modified in the last N hours (6 levels, 40 000 entries, 30 newest per root, cache/shader/steamapps folders skipped, symlinks not followed); Unreal `Saved/Config/**/GameUserSettings.ini` / `Engine.ini` whatever their date |

Limits: each copied file at most 5 MB (bigger ones keep the first 1 MB and the last 4 MB with a
`[... cut N bytes of M ...]` marker, noted in the README), 120 MB uncompressed in total, then
files are skipped with a note. Every missing source (no Steam, no crash report, a command that
failed or timed out) is a line under "Not included / problems" in that folder's README, never
an error; only failing to write the zip throws. The zip is written with `ditto -c -k --norsrc
--noextattr --noacl --keepParent` (no `._` files). Why not `eventMessage CONTAINS "D3DM"` in
the log predicate: message-text clauses made `log show` scan 24 h in 2 min 11 s against 11 s
for process/category clauses, so the split happens in Swift. macOS Game Mode is not included:
gamepolicyd logs nothing readable about it (24 h: one "requestLaunchGamesApp").

### CLI
```
cross bottle set <bottle> debug on|off
cross debug export <bottle> [--out <file.zip>] [--since <hours>]   (default ~/Desktop/<default name>, 24 h)
cross debug sample <bottle> [--out <folder>]                      (default ~/Library/Logs/Gamify/<bottle>/)
```
`cross bottle show` moved its text into CrossCore (`Bottle.showLines`, `storageText`,
`performanceLines`) so the export prints the same; the output is unchanged apart from the new
`debugging` line.

### App (`DebugView.swift`)
A Debugging box under Performance: **Debugging mode** toggle (saves cross.json; help text says
what it changes, that the Metal HUD is shown in the game while it is on, and "applies to programs
started afterwards; for Steam games restart Steam"),
**Export Logs…** (NSSavePanel on the Desktop with the default name, export in the background
with the current step shown, then "Saved <name> (<size>)" and **Reveal in Finder**), **Sample
Running Game** (`Debug.sample` into the bottle's logs folder, then Reveal in Finder), and the
line "Send the zip when you report a problem." Every control has a `.help` tooltip.

### Verified (2026-10-23, scratch bottle `dbg` on winecx, CROSS_BOTTLES in the session scratchpad)
- `cross env dbg`: `WINEDEBUG=-all`, no MTL_HUD_LOG_ENABLED; after `cross bottle set dbg debug on`:
  `WINEDEBUG=+timestamp,+pid,err+all,fixme+all,warn+seh,warn+module,+loaddll` and
  `MTL_HUD_LOG_ENABLED=1`; `WINEDEBUG=-all cross env dbg` keeps `-all` (caller wins).
- `cross run dbg src/d3dtest/d3d11test.exe 1200 0` with stdout/stderr in a launch-log file: works
  with debugging on; the log grows from 5 lines / 261 bytes to 30 lines / 3.9 KB (timestamped
  `trace:loaddll` lines for d3d11test.exe (native), d3d11.dll, dxgi.dll …, `warn:module`, one
  `err:vulkan`, `fixme:keyboard`). Speed: 120.9 / 121.1 fps off vs 120.0 / 120.0 fps on (two runs
  each; the test is capped by the display, so this only shows no stall). In a first-start run
  the extra output was 61 lines in total.
- **metal-HUD lines did not appear for d3d11test/d3d12test** (superseded 2026-11-06, see "HUD
  frame log fixed" below: with `MTL_HUD_ENABLED=1` d3d11test logs them) (windowed, fullscreen, 10-50 s,
  with and without `MTL_HUD_ENABLED=1`, `MTL_HUD_MIN_WIDTH_REQUIRED=0`, frontmost or not): with the
  HUD off libMTLHud is not even loaded for them, with it on it loads but logs nothing. In a real
  game it works: the Split Fiction runs of 2026-10-22 (bottle `hud` setting off, only
  `MTL_HUD_LOG_ENABLED=1`) have 155-280 `metal-HUD:` lines in their launch logs, and the unified
  log still held 3858 of them, which the export's `system-log/metal-hud.txt` picked up.
- `cross debug export dbg`: 16 s, 303 KB; README.txt at the top and in each of the 7 folders;
  `gamify/` 6-7 files, `system/` 9, `logs/` the launch logs, `system-log/` 5 (d3dmetal.txt 38
  lines, metal-hud.txt 3858, wine.txt newest 20000 of 136027), "not included" notes for Steam
  (not installed), crash reports (none in 24 h), samples (no game running). First version took
  2 min 36 s and produced `._` files and a 300 KB gamepolicyd file: fixed as described above.
- With a fake game (d3d11test.exe in `C:\Program Files\TestGame` added as a program,
  `logs/log_1.txt`, AppData `TestGame/Saved/Logs/TestGame.log` and `Saved/Config/Windows/Engine.ini`
  + `GameUserSettings.ini`) and `d3d11test.exe 2000` running: export 32 s, 384 KB, `samples/` with
  `…-processes.txt` (8 bottle processes + wineserver, ps state SN, 24.5% CPU),
  `…-sample-d3d11test.txt` (535 KB, "Code Type: X86-64 (translated)", symbolicated
  `__wine_main (in ntdll.so)` stacks) and `…-sample-wineserver.txt`; `game-logs/Test Game/logs/log_1.txt`
  and `game-logs/AppData Local/TestGame/Saved/...` (4 files). The game kept running (113 fps
  while sampled, 120 otherwise).
- `--since 170`: `crash-reports/wine-2026-10-17-165353.ips` included; `ExcUserFault_steam_osx-…`
  (Mac Steam) and `statustest-…` not.
- A 7.2 MB launch log is cut to 5 MB with the marker and a README note.
- `cross debug sample dbg` (8 s) and `--out <folder>`: processes + game + wineserver files.
- The app builds (`app/build.sh`). **Not checked on screen**: screen access to the app was
  declined, so the box, the save panel and Reveal in Finder were not seen or clicked.
- Not tested: `steam-check.txt`/`steam-games.txt` on a bottle with Steam (the scratch bottle
  has none; the user's bottles were not touched), a real crash, a real frozen game.

### HUD frame log fixed (2026-11-06, scratch bottle `cpu` on winecx, M4 Max, macOS 27.2)
- Found on the Mac Studio while measuring Ori: with `MTL_HUD_LOG_ENABLED=1` and
  `MTL_HUD_ENABLED` unset or `0`, `src/d3dtest/d3d11test.exe` gives zero `metal-HUD:` lines; with
  `MTL_HUD_ENABLED=1` it gives them. Since `PerformanceSettings.environment` sets
  `MTL_HUD_ENABLED=0` when `hud` is off, debugging mode's frame log never worked on a default
  bottle. Now `Debug.environment` is `MTL_HUD_ENABLED=1` + `MTL_HUD_LOG_ENABLED=1`.
- `cross env cpu` with debug off: `MTL_HUD_ENABLED=0`, no MTL_HUD_LOG_ENABLED; with debug on:
  `MTL_HUD_ENABLED=1`, `MTL_HUD_LOG_ENABLED=1`; `cross bottle show` prints `debugging on (…,
  MTL_HUD_ENABLED=1 MTL_HUD_LOG_ENABLED=1)` and `hud off  MTL_HUD_ENABLED=1 while debugging mode
  is on`.
- `cross run cpu d3d11test.exe 600 1` (10 s at 60 fps): debug off 0 `metal-HUD:` lines, debug on
  9 (`metal-HUD: 60,261.75,708.03,34.05,0.02,44.18,…` then 16.67 ms present intervals);
  `MTL_HUD_ENABLED=0` from the caller with debug on: `cross env` keeps the caller's 0 and the run
  has 0 lines (caller wins, and confirms the HUD has to be enabled to log).

## 32-bit DirectX and DirectX 9 games (2026-11-03)
Why: D3DMetal 3.0 ships only `x86_64-windows`/`x86_64-unix` and no `d3d9.dll`, and ntdll takes each
DLL from the first WINEDLLPATH entry that has `<entry>/<arch>-windows/<dll>.dll`. So in a D3DMetal
bottle (the default) every 32-bit DirectX 10/11 game and every DirectX 9 game silently fell
through to `lib/wined3d`: Wine's own renderer, feature level 9_3 (Vulkan renderer, winecx-full) or
10_1 behind a fake "NVIDIA GeForce 8800 GTX" (OpenGL, winecx). That is why Ori and the Blind Forest:
Definitive Edition (Unity 5.3, 32-bit `OriDE.exe`, D3D11) ran badly on the user's M1 MacBook Pro.
Code: CrossCore `Bottle.swift` (`Graphics32`, `Graphics9`), `Backends.swift`
(`Runtime.d3dmetalFallbacks`), `Runtime.environment(for:)`, `Performance.swift` (`graphics32(for:)`,
`graphics9(for:)`, `applyPerformance`); `cross bottle set ... graphics32|graphics9`; two pickers
under the Graphics picker; `scripts/winecx-env.sh`.

### Design
- Two per-bottle settings, only used when `graphics` is `d3dmetal` (the other backends cover both
  arches and DX9 themselves, so their environment is byte-for-byte what it was):
  `graphics32` (`dxmt` default, `dxvk`, `wined3d`) for 32-bit DirectX 10/11, and `graphics9`
  (`wined3d` default, `dxvk`) for DirectX 9 of both arches. Stored as `"graphics32"` and
  `"graphics9"` in cross.json; a file without them loads with the defaults, older apps ignore them.
- The chosen backends' folders go between D3DMetal's and `lib/wined3d`: first the 32-bit choice,
  then DXVK for DirectX 9 unless it is already there. D3DMetal has no `i386-windows`, so 32-bit
  processes skip it; its `x86_64-windows` has every 64-bit DLL DXMT and DXVK have except `d3d9.dll`
  (and `winemetal.dll`, which only DXMT's dxgi loads), so 64-bit DirectX 10/11/12 programs still get
  D3DMetal. A folder serves every DLL it has: DXVK's has `d3d9` and `d3d10core`/`d3d11`/`dxgi`, so
  `graphics32 dxvk` also brings DirectX 9 to DXVK, and `graphics9 dxvk` with `graphics32 wined3d`
  also brings 32-bit DX10/11 to DXVK. `bottle show` and the exported `WINECX_GRAPHICS32` /
  `WINECX_GRAPHICS9` say what programs really get.
- A choice that cannot run (DXVK on a runtime without MoltenVK, a backend that is not built) is
  left out, so its programs get wined3d, with one `cross: ... falls back to wined3d: ...` warning
  per process. `cross bottle set` and `cross bottle create --graphics32/--graphics9` refuse such a
  choice up front, like `set graphics dxvk` on winecx; the app only offers DXVK on runtimes with
  MoltenVK.
- `WINECX_GRAPHICS32` / `WINECX_GRAPHICS9` in the caller's environment win over cross.json, as
  `WINECX_GRAPHICS` does (an unknown value is an error).
- Why `graphics9` defaults to wined3d: the main session's d3d9test runs on DXVK were clean (below),
  so it was meant to default to DXVK if a real D3D9 game renders on it. Portal 2 (32-bit D3D9, the
  checkout's `bottles/steamtest`, Steam started from a shell with `runtimes/dxvk` after D3DMetal,
  DXVK cache and log in a scratch folder, nothing in the bottle changed) **started on DXVK**:
  `portal2_d3d9.log` "DXVK: v1.10.3 ... Apple M4 Max", a 3440x1440 swap chain, window "PORTAL 2 -
  Direct3D 9" (DXVK's dxgi was loaded too). But MoltenVK failed to compile 6 of its pipelines
  (`program_source:246:88: error: use of undeclared identifier 's0_2d_shadowSmplr'`,
  `VK_ERROR_INITIALIZATION_FAILED: Shader library compile failed`: the shadow-sampler variants,
  so those draws are dropped), and the Mac's screen was locked for the whole test, so window
  captures stayed black (also Steam's own page area) and the menu and a map could not be seen.
  Until a D3D9 game is seen rendering correctly, DXVK for DirectX 9 is opt-in. Flipping the
  default is `Graphics9.standard` plus the texts (HelpText, usage, this section).

### Mapping

| Setting (cross.json) | Value | WINEDLLPATH (D3DMetal bottle; `<rt>` = `runtimes/<runtime>`) | Extra environment | Files (`prepareBackend`) |
|---|---|---|---|---|
| `graphics32` | `dxmt` (default) | `runtimes/d3dmetal:runtimes/dxmt:<rt>/lib/wined3d:<rt>/lib/wine` | `DXMT_CONFIG_FILE=runtimes/dxmt/dxmt.conf` | `winemetal.dll` into `system32` (x86_64) and `syswow64` (i386) when missing; not DXMT's nvapi64/nvngx (D3DMetal has its own) |
| `graphics32` | `dxvk` | `runtimes/d3dmetal:runtimes/dxvk:...` (DX9 goes to DXVK too) | `DXVK_CONFIG_FILE`, `DXVK_STATE_CACHE_PATH` = `DXVK_LOG_PATH` = `<prefix>/cache/dxvk`, `WINEDLLOVERRIDES` += `vulkan-1=b` | `cache/dxvk` |
| `graphics32` | `wined3d` | `runtimes/d3dmetal:<rt>/lib/wined3d:<rt>/lib/wine` (before 0.10) | | |
| `graphics9` | `wined3d` (default) | nothing added | | |
| `graphics9` | `dxvk` | `runtimes/dxvk` after the 32-bit choice, e.g. `runtimes/d3dmetal:runtimes/dxmt:runtimes/dxvk:...` | DXVK's, as above | `cache/dxvk` |

Everything D3DMetal needs stays (`CX_APPLEGPTK_LIBD3DSHARED_PATH`, `D3DM_*`, `DYLD_FALLBACK_*`,
`WINECX_GRAPHICS=d3dmetal`); D3DMetal bottles also get `WINECX_GRAPHICS32` / `WINECX_GRAPHICS9`
(the effective values). New D3DMetal bottles get `winemetal.dll` from wineboot itself (it copies
what is in WINEDLLPATH); existing ones get it from `applyPerformance` before their next launch.

### CLI
```
cross bottle create <name> ... [--graphics32 dxmt|dxvk|wined3d] [--graphics9 dxvk|wined3d]
cross bottle set <name> graphics32 dxmt|dxvk|wined3d
cross bottle set <name> graphics9 dxvk|wined3d
cross bottle show <name>      graphics32 / graphics9 lines: the choice and what those programs get
```
`set graphics32|graphics9` prints the two `bottle show` lines and runs `applyPerformance(force:)`
like `set graphics`; on a bottle that is not D3DMetal it saves the value and says it only matters
for D3DMetal bottles. `bottle create` prints `(winecx-full, d3dmetal, 32-bit dxmt, DX9 wined3d, ...)`.

### App
Under the Graphics segmented picker in the bottle header: **32-bit games** (DXMT / DXVK / wined3d)
and **DirectX 9 games** (DXVK / wined3d), two small menu-style pickers side by side (segmented
ones were wider than the Graphics picker and squeezed the bottle name and path into three lines
at the default window width; checked on screen 2026-11-03), disabled unless the bottle is D3DMetal, DXVK
listed only when the bottle's runtime has MoltenVK (or is already chosen). Each change goes through
`AppModel.setGraphics32` / `setGraphics9`: save cross.json, reload, `applyPerformance` in the
background (winemetal.dll, cache/dxvk), exactly like `setGraphics`. Tooltips in HelpText.swift
(`graphics32Picker`, `graphics9Picker`, `fallbackPickerDisabled`), listed under Hover help; the
Graphics and New Bottle texts now say where 32-bit and DirectX 9 games go.

### Verified (2026-11-03, M4 Max, macOS 27.2, CROSS_BOTTLES in the session scratchpad, runtimes from the checkout)
`cross run <bottle> <exe> 120 1` with `src/d3dtest/d3d11test.exe` (64-bit), `src/d3dtest32/d3d11test32.exe`,
`src/d3d9test/d3d9test.exe` (32-bit) and `d3d9test64.exe`; "before" = the CLI built from main in the
same bottle.

| bottle `t` (winecx-full, d3dmetal) | d3d11test (64-bit) | d3d11test32 | d3d9test (32-bit) | d3d9test64 |
|---|---|---|---|---|
| before (main) | (unchanged) | Apple M4 Max (vendor 0x106b device 0x1b020209 vram 4095 MB), FL 0x9300 = wined3d Vulkan, 122.7 fps | NVIDIA GeForce 8800 GTX (driver nvd3dum.dll, vendor 0x10de device 0x0191), 120 frames in 60 ms (vsync ignored) = wined3d GL | |
| defaults (dxmt, wined3d) | AMD Compatibility Mode (vendor 0x10de device 0x66af vram 53084 MB), FL 0xb000, 119.9 fps = D3DMetal | **Apple M4 Max (vendor 0x106b device 0x0000 vram 1966 MB), FL 0xb000**, 122.4 fps = DXMT | GeForce 8800 GTX, 2000 fps = wined3d | GeForce 8800 GTX, 2181.8 fps |
| `graphics32 wined3d` | | FL 0x9300 (vram 4095 MB), 120.8 fps = wined3d | | |
| `graphics32 dxvk` | | Apple M4 Max (vram 3072 MB), FL 0xb000, 121.8 fps = DXVK | Apple M4 Max (driver nvd3dum.dll, vendor 0x106b device 0x1b020209), 119.4 fps = DXVK | |
| `graphics32 dxmt` + `graphics9 dxvk` | AMD Compatibility Mode, FL 0xb000, 120.0 fps | Apple M4 Max (device 0x0000, vram 1966 MB), FL 0xb000, 123.0 fps = DXMT | Apple M4 Max (driver nvd3dum.dll ...), 118.1 fps = DXVK | Apple M4 Max, 119.2 fps = DXVK |

- Bottle `p` (winecx, d3dmetal): before, d3d11test32 got "NVIDIA GeForce 8800 GTX (vendor 0x10de
  device 0x0191 vram 4095 MB)" FL 0xa100 at 3157.9 fps (wined3d GL); now "Apple M4 Max (vendor 0x106b
  device 0x0000 vram 1966 MB)" FL 0xb000, 123.3 fps (DXMT also works on plain winecx); d3d11test
  D3DMetal, d3d9 wined3d unchanged. `set p graphics9 dxvk` and `set w graphics32 dxvk` are refused
  ("DXVK needs Vulkan (MoltenVK), which the 'winecx' runtime does not have; use a winecx-full bottle").
- `cross bottle create t --runtime winecx-full --graphics d3dmetal --storage unlimited` (16 s):
  `system32/winemetal.dll` and `syswow64/winemetal.dll` (identical to `runtimes/dxmt/i386-windows`)
  present; cross.json has `"graphics32" : "dxmt"`, `"graphics9" : "wined3d"`. Pre-launch repair
  (the path an existing D3DMetal bottle takes): with both `winemetal.dll` deleted from bottle `p`,
  the next `cross run p d3d11test32.exe` put them back and ran on DXMT (FL 0xb000, 123.1 fps).
- `cross env --export` of wined3d, dxvk and dxmt bottles on both runtimes (cross.json files without
  the new keys), built from main and from this branch: identical. D3DMetal bottles differ by exactly
  `DXMT_CONFIG_FILE`, `WINECX_GRAPHICS32=dxmt`, `WINECX_GRAPHICS9=wined3d` and the dxmt entry. All 6
  `WINECX_GRAPHICS32`/`WINECX_GRAPHICS9` combinations on both runtimes give the WINEDLLPATH and
  variables of the Mapping table (warnings on winecx), and `scripts/winecx-env.sh` (bash and zsh)
  gives the same WINEDLLPATH and effective values as `cross env` in all 24 cases; for
  `WINECX_GRAPHICS=wined3d|dxvk|dxmt` its whole environment equals the old script's.
- Old cross.json (`{"runtime":"winecx-full","graphics":"d3dmetal"}`): `bottle show` prints
  `graphics32  dxmt  32-bit DirectX 10/11 programs: DXMT (D3DMetal is 64-bit only)` and
  `graphics9  wined3d  DirectX 9 programs, 32- and 64-bit: wined3d (D3DMetal has no DirectX 9)`; a
  wined3d bottle prints `(D3DMetal bottles only)` for both.
- Steam with the new default, fresh scratch bottle `st` (winecx-full, d3dmetal): `cross store
  install st steam` (cached installer, client bootstrapped, 65 s), then `WINEDEBUG=+loaddll cross
  steam st`: "Sign in to Steam" window after about 6 s, rendered normally; stopped with `cross run st
  .../steam.exe -shutdown`. Today's Steam client is 64-bit (`steam.exe`, `steamsysinfo.exe`, the
  cef.win64 webhelper: PE32+), so its dxgi loads came from D3DMetal as before; the only 32-bit
  processes were `gldriverquery.exe` and `vulkandriverquery.exe` (OpenGL/Vulkan, no dxgi), so no
  Steam process loaded DXMT.
- The app builds (`app/build.sh`). **Not checked on screen** (the screen was locked): the two
  pickers, their tooltips and their disabled state.
- Not tested: Ori and the Blind Forest itself (not installed on this Mac) or any other real 32-bit
  DX10/11 game; Portal 2 visually (above); D3D10 programs (Wine's d3d10.dll over DXMT's d3d10core).

## CPU cores (2026-11-06)
Why: Ori and the Blind Forest Definitive Edition (Unity 5.3.2, 32-bit, DXMT since 0.10) renders
fine on the Mac Studio (M4 Max, 16 cores; GPU about 2 ms per frame) but stutters and its sound
crackles. Unity 5.3 creates one "Worker Thread" per core minus one, and they busy-wait in game
code at about 85% CPU each: 15 of them on the M4 Max, which starve the main and audio threads
under Rosetta. CrossOver's Wine has an answer, CW HACK 24711 in `dlls/ntdll/unix/system.c`
(`init_cpu_info`): `WINENCPU=<n>` makes ntdll report n processors when n is above 0 and below the
real count (otherwise it is ignored). `GetSystemInfo().dwNumberOfProcessors`,
`GetActiveProcessorCount` and the process and system affinity masks then all say n. Setting the
process affinity alone does not change the count games read.

### Measurements (Ori's title/menu, one minute each, Metal HUD frame log, 2026-11-06)

| Processors the game sees | fps | frames > 20 ms | frames > 100 ms per minute |
|---|---|---|---|
| 16 (all, the default) | 41 | 15% | 47 |
| 8 (`WINENCPU=8`) | 60 | 4.3% | 0 |
| 4 | 55 | 1.9% | longer load stalls |
| 2 | worse than the default | | |

So half the cores is the recommendation. This is a per-game choice (fewer worker threads hurt
engines that use them well), hence a per-bottle setting that defaults to all.

**Caveat (added the same night):** the frame numbers above are contaminated. Unity throttles
its frame rate while its window is not frontmost, and the user was typing in Claude during some
of the one-minute windows (the 16-CPU window among them), so the fps and stall counts are not
comparable. What is proven is the CPU side: with 16 processors the game runs at ~1400% CPU
(15 busy-waiting workers), with 8 at ~200%. A clean comparison needs the game focused and
untouched at the title screen for each value. The remaining stutter (200-300 ms on every first
hover over a menu item) is not the worker threads at all: it is Rosetta's software emulation of
x87 floating point, which Unity 5.3's 32-bit Mono JIT emits for every float operation of the
game's C# code (NOTES.md, Ori bullet of 2026-11-06; measured ~97x slower than SSE2 in the
bottle). That cost has no fix at Gamify's level.

### Design
- `PerformanceSettings.cpus: Int?` (cross.json `"performance": {"cpus": 8}`; absent = all,
  decoded with `decodeIfPresent`, so older files load unchanged). `environment(graphics:)`
  exports `WINENCPU=<n>` only when it is set; like every performance variable, a non-empty
  `WINENCPU` in the caller's environment wins. `PerformanceSettings.hostCPUs` is
  `ProcessInfo.activeProcessorCount`.
- ntdll reads the variable at process start, so it applies to programs started afterwards; a
  Steam game inherits Steam's environment, so Steam has to be restarted (Restart Steam).
- A bottle moved to a Mac with fewer cores than its `cpus` simply sees all of them (ntdll ignores
  the value); `cross bottle show` says so.
- `scripts/winecx-env.sh` passes `WINENCPU` on when it is set and leaves it unset otherwise.

### CLI
```
cross bottle set <name> cpus <n>|all     1 to this Mac's cores (16 here); this Mac's count is stored as all
cross bottle show <name>                 cpus  all   processors programs see (WINENCPU); all = the Mac's 16
                                         cpus  8     WINENCPU=8: processors programs see; all = the Mac's 16
cross env <name>                         WINENCPU=8
```

### App
A menu-style **CPU cores** picker in the Performance box's second row (after FPS cap): "All
(16)" and the even counts below this Mac's (14, 12, … 2), plus the bottle's own value when it is
something else (an odd count set with the CLI, or a count from a bigger Mac). Saved through
`AppModel.setPerformance` like the other performance controls. Tooltip `HelpText.perfCPUs`
("Hover help", performance box).

### Verified (2026-11-06, M4 Max 16 cores, macOS 27.2, scratch bottle `cpu` on winecx, CROSS_BOTTLES in the session scratchpad, runtimes from the checkout)
- A mingw test program (`i686-w64-mingw32-gcc` and `x86_64-w64-mingw32-gcc`; prints
  `GetSystemInfo().dwNumberOfProcessors`, `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)` and
  `GetProcessAffinityMask`) under `cross run`: default `16 16 0xffff 0xffff`; after `cross bottle
  set cpu cpus 8` both the 32- and the 64-bit build print `8 8 0xff 0xff`, `cross env cpu` shows
  `WINENCPU=8` and cross.json has `"cpus" : 8`; `WINENCPU=4` from the caller wins (`cross env`
  `WINENCPU=4`, the program prints 4 and `0xf`); `cross bottle set cpu cpus all` removes the key
  from cross.json and the variable from `cross env`, and the program prints 16 again.
- `set cpus 0`, `17`, `abc` fail with "cpus must be a number from 1 to 16 (this Mac's cores) or
  all"; `set cpus 16` stores all.
- `scripts/winecx-env.sh` sourced with `WINENCPU` empty leaves it unset, with `WINENCPU=6` exports 6.
- The app (`app/build.sh`, started with CROSS_ROOT = the checkout and CROSS_BOTTLES = the scratch
  folder; window captured with `swift scripts/listwindows.swift` + `screencapture -l <id> -x`): the
  Performance box shows "CPU cores 8" for the bottle set to 8 and "All (16)" after `cpus all`.
  **Not clicked**: the menu was not opened and no value was picked in the app (no Accessibility
  here); the picker writes through the same `setPerformance` path as the other controls.
- **Not measured with the setting itself**: the Ori numbers above were taken with `WINENCPU` set
  by hand on the user's bottle, before this setting existed.

## x87 acceleration (2026-11-06)
Why: Rosetta 2 runs x87 floating point (the 8087 register stack) in software. Native x86 code
built since the 2000s uses SSE, but Unity 5's 32-bit Mono JIT emits x87 for every float
operation of a game's C# code, so 32-bit Unity games (Ori and the Blind Forest Definitive
Edition) stutter and stall 200-300 ms on menu hovers on Apple Silicon (NOTES.md 2026-11-06:
`sample` puts the main thread in libRosettaRuntime's x87 routines; a float loop built with
`-mfpmath=387` ran ~97x slower than with SSE in the bottle). Gamify's own Wine builds its i386
DLLs with SSE since 2026-10-17; the game's JIT code cannot be rebuilt.

[x87sidecar](https://github.com/athei/x87sidecar) (Alexander Theißen, MIT; successor of
Lifeisawful's rosettax87_jit, which GameSir's GameHub ships, docs/gamehub-analysis.md) hooks
libRosettaRuntime's `translate_insn`: runs of x87 instructions go over Mach IPC to a native
arm64 process that returns ARM64 code for them, computed in binary64 instead of 80-bit. In
cooperative mode the target hands over its own task port, so the sidecar needs no entitlement,
no root and no password; Wine's loader must start each 32-bit process through it.

### Pieces
- `src/patches/loader-rosetta-x87.patch` (ntdll unix side, applied by both build scripts):
  ported from athei/wine `cx-26-patched` commit f837e313f7 to our CrossOver 25.1 tree. With
  `ROSETTA_X87_PATH=<sidecar>` set, an i386 child (`exec_wineloader` knows the machine of its
  image) is exec'd as `<sidecar> --cooperative <wineloader> <args>`, and so is the first process
  of a launch when its first argument is an existing i386 PE file (CrossOver 25.1 on macOS has
  no preloader and runs that program in the same WoW64 process, so athei's version, which
  relies on a re-exec, would never see it; `WINEX87SIDECARSTARTED` stops a loop when the sidecar
  execs the loader without the hook). The loader then hands its task port to the sidecar in
  `__wine_main` (`x87_cooperative_handshake`, as athei's) and waits for the hook. Without the
  variable nothing changes; athei's compatdb.so rules and bundled default are left out. When the
  hook cannot be installed (an unknown Rosetta), the program runs without it and stderr says
  `RUNNING WITHOUT X87 ACCELERATION`.
- `runtimes/x87sidecar/` (`scripts/build-x87sidecar.sh`, commit 03581e1): the flat
  `x87sidecar` binary (arm64, ad hoc signed, no entitlements), its LICENSE and a VERSION file
  with the `--probe` result. `scripts/package-app.sh` ships it when built; docs/LICENSING.md row.
- `PerformanceSettings.x87` (`off` default | `sidecar`, cross.json `"performance": {"x87":
  "sidecar"}`), mapped in `environment(graphics:x87Sidecar:)`. `Runtime.x87Sidecar` is the
  binary only when the bottle's runtime carries the patch (`hasX87SidecarLoader`: its
  `ntdll.so` contains `X87_SIDECAR_BOOTSTRAP`, read once per file) and runtimes/x87sidecar holds
  it, so a bottle on an older runtime gets no variable at all; `bottle show` then says why.
  A caller's `ROSETTA_X87_PATH` wins, like every performance variable.
- 64-bit programs never start under the sidecar (they use SSE for float math anyway). Every
  32-bit process does, one sidecar process each (a few MB), Steam's 32-bit helpers included.

### Requirements (plainly)
- An Apple Silicon Mac with Rosetta 2. Every M-series chip runs the same Rosetta, but the
  sidecar finds its hook sites in the installed Rosetta by pattern and refuses one it does not
  recognise; the game then runs as before (stock speed) and its stderr/launch log says
  `RUNNING WITHOUT X87 ACCELERATION`. Verified here only on an M4 Max with macOS 27.2 (26B123);
  x87sidecar's own CI runs macOS 15, 26 and 27, and the binary is built for macOS 14.0 or later.
  **Not tested on an M1** or on another macOS build: run
  `<Gamify.app>/Contents/SharedSupport/root/runtimes/x87sidecar/x87sidecar --probe` there; it
  prints `supported` (exit 0) when the hook can be installed. One probe line differs by chip
  generation (`MXCSR FTZ/DAZ in FPCR.FZ/FIZ (FEAT_AFP)` here); it only matters with
  `X87_IGNORE_FTZ_DAZ=1`, which is off.
- No root, no entitlements, no developer-tools password, no SIP change: cooperative mode, the
  ad hoc signed flat binary (the `x87sidecar_entitled` build is not used).
- 32-bit (i386) Windows programs only, in our new-style WoW64 (i386 code inside the 64-bit Wine
  process, Rosetta's 32-bit compatibility mode): verified with `src/x87bench` and Ori. 64-bit
  programs are never started under it.
- A Gamify runtime built with `loader-rosetta-x87.patch` plus `runtimes/x87sidecar`, i.e. a
  release installed from the DMG; on an older runtime the setting does nothing.

### Caveats
- Precision: binary64 arithmetic. At the 53-bit precision control Windows programs run with,
  results match real x87 while values stay in the binary64 exponent range; at 64- or 24-bit
  precision control, for 64-bit integers above 2^53 in arithmetic and for sequences that carry
  extra precision between instructions (`fyl2x`-based `pow`) they differ in the last bits.
- A guest memory fault inside sidecar-translated x87 code aborts the process with `rosetta
  error: unexpectedly need to EmulateForward on a synchronous exception` where stock Rosetta
  would call the program's handler. A game that dies that way can run with
  `X87_PRECISE_FAULTS=1` in the caller's environment (costs up to 7% on x87 loops and much more
  on x87 stores into write-combined memory).
- The sidecar refuses a Rosetta runtime whose hook sites or assumptions it does not recognise
  (`runtimes/x87sidecar/x87sidecar --probe` shows the verdict; run it after a macOS update);
  the program then runs at stock speed.
- The sidecar sets `ROSETTA_DISABLE_AOT=1` for the hooked process (the hook lives in Rosetta's
  JIT path), so Wine's own x86_64 code in that process is JIT-translated rather than taken from
  Rosetta's AOT cache, and its children inherit that.

### CLI
```
cross bottle set <name> x87 sidecar|off
cross bottle show <name>     x87  off      32-bit programs: x87 math emulated by Rosetta (sidecar = x87sidecar, ROSETTA_X87_PATH)
                             x87  sidecar  ROSETTA_X87_PATH=<root>/runtimes/x87sidecar/x87sidecar: 32-bit programs start under x87sidecar
                             x87  sidecar  no effect: the winecx-full runtime cannot start programs under x87sidecar (it needs a runtime built with loader-rosetta-x87.patch)
cross env <name>             ROSETTA_X87_PATH=...
```
`set x87 sidecar` on a runtime without the patch prints the same "no effect" reason.

### App
A **Fast x87 (32-bit)** toggle in the Performance box's second row (after CPU cores), saved
through `AppModel.setPerformance`. It is disabled (while off) when the bottle's runtime cannot
use it, with a tooltip that says a newer runtime from the DMG is needed. Tooltips
`HelpText.perfX87` / `perfX87Unavailable` ("Hover help", performance box).

### Verified (2026-11-06, M4 Max, macOS 27.2 (26B123), runtimes/winecx-full-x87 through a test CROSS_ROOT whose runtimes/winecx-full points at it, scratch bottle `x87test`)
- `x87sidecar --probe`: `supported` (translate_insn, decode_opcode, opcode table 668 names,
  fragment tree root found).
- `src/x87bench` (the same float loop, 50 M iterations = 250 M float ops, i686 mingw, `-O2`):

  | build | x87 off (Rosetta) | x87 sidecar |
  |---|---|---|
  | `x87bench387.exe` (`-mfpmath=387`) | 4.816 s | 0.562 s (8.6x faster) |
  | `x87benchsse.exe` (`-msse2 -mfpmath=sse`) | 0.072 s | 0.072 s |

  Same checksum (2.557494e+10) in all runs. Launch paths: `cross run` (first process; log line
  `err:module:x87_sidecar_exec ROSETTA_X87_PATH: attaching x87sidecar --cooperative ...` with
  WINEDEBUG=err+all) 0.558 s; `cross cmd x87test /c C:\x87bench\x87bench387.exe` (an i386 child
  of the 64-bit cmd.exe) 0.560 s; `X87_FORCE_UNSUPPORTED=1` (the sidecar's "unknown Rosetta"
  path): the banner `WARNING: X87SIDECAR COULD NOT HOOK ROSETTA ... RUNNING WITHOUT X87
  ACCELERATION`, the program runs once at stock speed (4.817 s), no exec loop.
- The same bottle on the live, unpatched `runtimes/winecx-full` with `x87 sidecar`: `bottle show`
  says "no effect", `cross env` has no `ROSETTA_X87_PATH`, and even a hand-set one is ignored
  by that ntdll (4.797 s).
- The x87 runtime with `x87 off` creates a prefix and runs everything as before (bottle create,
  wineboot, the SSE/x87 runs above at stock speed).
- `runtimes/winecx-x87` (the plain runtime with the patch, 2 min 38 s of make), scratch bottle
  `x87plain`: `x87bench387.exe` 4.640 s with `x87 off`, 0.545 s with `x87 sidecar`.

### Ori and the Blind Forest DE (2026-11-06, Mac Studio M4 Max, macOS 27.2)
Setup: the user's `Steam` bottle in Application Support (its own settings, `cpus 3`, DXMT for the
32-bit D3D11), launched directly with `MTL_HUD_ENABLED=1 MTL_HUD_LOG_ENABLED=1 cross run Steam
.../oriDE.exe` through a test CROSS_ROOT whose `runtimes/winecx-full` is `winecx-full-x87`, so
every run used the patched runtime and only `ROSETTA_X87_PATH` (from the caller) differed; the
bottle's cross.json and `.runtime` were not changed (the patched runtime's wine.inf got the
installed app's mtime so the prefix was not updated). Steam (the installed 0.11 app's) kept
running. One scripted sequence per run: title screen 30 s, Return (loads the user's save
straight into gameplay), 45 s with Ori standing, a 10 s `sample`, Esc, two passes of
Down×3/Up×3 in the pause menu, with the game frontmost (activated by pid) and nothing typed
on the Mac during the windows except where noted. Present intervals from the Metal HUD log:

| Run | x87 | Gameplay 45 s: fps | > 20 ms | > 50 ms | > 100 ms | worst |
|---|---|---|---|---|---|---|
| A | Rosetta | 56.3 | 2.9% | 33 | 6 | 333 ms |
| A2 | Rosetta | 46.9 | 7.4% | 58 | 27 | 550 ms |
| B | x87sidecar | 59.7 | 0.5% | 0 | 0 | 33 ms |
| B2 | x87sidecar | 59.8 | 0.3% | 0 | 0 | 33 ms |

A2's window has HUD lines for only 25 of its 45 s (a message from the user reached Claude
during it, most likely typed on this Mac, and Unity stops rendering while it is not the key
window), so A is the clean stock baseline; A2's frames that were drawn still show the stalls. Pause-menu hovers (6 key presses
per pass): A 3 then 14 frames above 100 ms (worst 150 and 283 ms); A2 pass 2 one (117 ms),
pass 1 unusable (focus); B2 none above 50 ms (worst 50 and 33 ms), **but** in B2 the menu showed
controller button prompts and the highlight was in the same place before and after, so it is
not proven that those keys moved it; in B the Esc came while the save's "Ability Point" message
was up and opened no menu. The idle title screen was smooth in both (A 59.8 fps, 0.4% > 20 ms;
B 59.3 fps, 1.2%, worst 50 ms).

`sample` during the gameplay window, share of each thread's non-waiting samples in "Rosetta
Runtime Routines" (where the x87 emulation lives; with the sidecar Rosetta's AOT cache is off,
so the remaining code shows as "Rosetta JIT" instead of unnamed AOT code): main game thread
A 15.3%, A2 14.9% -> B 6.0%, B2 3.7%; the busy-waiting Unity worker A 18.8%, A2 16.9% -> B 0.0%,
B2 0.0%. Time to the first frames: 31-34 s stock, 33 and 44 s with the sidecar. The sidecar
logged only informational lines (`x87 cache: block ... translated again, resetting cache`, 12 per
run), no error and no fallback banner.

The user, watching without being told which run was which, wrote during B "I don't know what you
did but the game suddenly runs smoothly" and during A2 "the game stutters again".

Side effect: Ori autosaved once during B2 (`saveFile0.sav` at 17:03:15, Ori standing where the
user had left it); the user's own backups (`saveFile0_bkup0/1.sav`, 16:37) were untouched.

**Second A/B (main session, 2026-11-06 18:45-18:53, released 0.13, nothing else running):** the
first A/B above did not reproduce. Both arms ran the installed 0.13 runtime (the loader patch is
inert without the setting); only the bottle's `x87` differed, with `cpus 3` and no cap. Each run:
title, Return (main menu), Return (Start Game), save-slot screen with slot 1 preselected, Space
loads the save. Gameplay was confirmed by screenshot and by the game's memory (about 1.1 GB with a
level loaded, 0.85-0.93 GB at the menus), then 20 s standing at the Sunken Glades Spirit Well and
about 15 s walking right and left. The save was snapshotted before and restored after each run.

| Run | x87 | CPU | standing fps | > 50 ms | worst | moving fps | > 50 ms | worst |
|---|---|---|---|---|---|---|---|---|
| 1 | off | 148% | 59.3 | 0 | 33 ms | 59.1 | 0 | 33 ms |
| 2 | sidecar | 65% | 59.6 | 1 | 57 ms | 58.9 | 3 | 55 ms |
| 3 | off | 128% | 59.5 | 0 | 47 ms | 59.1 | 1 | 56 ms |
| 4 | sidecar | 63% | 59.7 | 0 | 47 ms | 58.8 | 1 | 50 ms |

No dsound underruns and nothing above 100 ms in any run. On the Mac Studio, at this spot, frame
pacing is the same either way and the sidecar cuts Ori's CPU by more than half; the first A/B's
stock stalls were most likely caused by other load on the machine at the time (other sessions were
building runtimes and running Ori then). Not measured: a heavier scene (an earlier stock run at
another spot in Sunken Glades held only ~35 fps) and the M1, where the CPU saving is the part that
could matter. An earlier attempt (18:38-18:42) sat on the save-slot screen the whole time because
its key sequence skipped the main menu: menu numbers are not gameplay numbers.

Not measured: the M1 MacBook (expected to gain at least as much, untested), audio crackle,
longer play, other 32-bit games, the pause-menu hover stall with the sidecar beyond doubt (see
B2 above), `X87_PRECISE_FAULTS`. Default stays `off`: one game on one Mac is not enough to turn
it on for every 32-bit program (precision, the abort-on-fault behaviour, and Rosetta's AOT cache
off in those processes); the recommendation is to turn it on for Ori and other 32-bit Unity games.

## Game Mode (2026-11-06)
Why: macOS Game Mode gives the frontmost full-screen game first claim on the CPU and GPU, lowers
background work and doubles the Bluetooth polling rate of controllers and AirPods. It never turned on
for a game in Gamify: macOS decides "this is a game" only from an app bundle's `Info.plist`
(`LSSupportsGameMode`, `GCSupportsGameMode` or a games `LSApplicationCategoryType`), and every Wine
process ran as a bare loader (`lsappinfo`: bundle id NULL), whose embedded plist LaunchServices never
reads (`loader-plist-gamemode.patch` put the keys there without effect). The Metal HUD said "Game
Mode Off" for Ori even full screen.

### What macOS needs (probes, scratch bottle, `d3d11test32.exe` full screen on DXMT)
- A bundle, `X.app/Contents/{Info.plist, MacOS/X}`, with the keys: gamepolicyd logs `Found game
  GameProcess("X", ..., labelReason=LSSupportsGameMode (Info.plist))` when the process checks in.
- The app frontmost **and** full screen. Wine's full-screen window (a borderless screen-sized
  window above the menu bar) counts; no native full-screen Space is needed. Frontmost and
  windowed: `Game mode disabled.`
- The bundle's executable may be a copy or a hard link of the loader (ad hoc signed, its signature
  bound to the loader's own plist: no effect on launch or Game Mode). A symlink does not work
  (gamepolicyd follows it to the loader outside the bundle: `Ignoring`).

### How (`src/patches/ntdll-gamemode-bundle.patch`, ntdll unix side)
CrossOver already runs every child process from a hard link to the loader named after the program
(`$TMPDIR/winetemp-<loader id>/<exe>`, CW HACK 22144, the Dock name). That link now lives in a
minimal bundle, `$TMPDIR/winetemp-<loader id>/<exe>.app/Contents/MacOS/<exe>`, next to an
`Info.plist` with the loader's keys (name = the exe's file name, as before; bundle id
`local.gamify.wine.<exe>`) and the three Game Mode keys; a copy where a hard link fails (runtime
on another volume), the flat link if the bundle cannot be made. The first process of a launch
(`cross run <bottle> game.exe`, `cross steam`) re-execs itself through the same bundle; a 32-bit
one goes through x87sidecar with the bundled path as its loader, so `x87 sidecar` keeps working.
No CrossCore, app or packaging change: the runtime's `ntdll.so` changes, so the release that
carries it is a full DMG update (runtime-version changes). Details: docs/codeweavers-patches.md
"ntdll-gamemode-bundle.patch".

Every Wine process that opens the Mac driver (windows, clipboard) is therefore a game to macOS,
Steam included; only a frontmost full-screen one turns Game Mode on, and the user can switch it
off per game from the Game Mode item in the menu bar. LaunchServices registers each `<exe>.app` the
first time it runs.

### Verified (2026-11-06, Mac Studio M4 Max, runtime built in a worktree)
- Scratch bottle, every launch path, gamepolicyd `Game mode status is now on` while frontmost and
  full screen, `lsappinfo` bundle id `local.gamify.wine.<exe>`: 32-bit first process
  (`cross run`, DXMT); the same with `x87 sidecar` (sidecar attached to
  `.../d3d11test32.exe.app/Contents/MacOS/d3d11test32.exe`); a 32-bit child with the sidecar
  (`cross cmd <bottle> /c start /wait /unix ...`; a child's process title is its Windows path, so
  find it by `ps` comm, not `pgrep -x`); 64-bit on D3DMetal. x87bench still 0.54 s with the
  sidecar vs 4.51 s without. A trivial first process starts in 0.51 s vs 0.50 s (the extra exec
  costs nothing measurable).
- Ori (Steam bottle, `x87 sidecar`, `cpus 3`, full screen 3440x1440, launched with `cross run`
  while Steam ran): Metal HUD "Game Mode On" at the save slots and in gameplay; gamepolicyd kept it
  on through every measurement window (one 20 ms pause). The installed 0.13 runtime on the same
  spot: "Game Mode Off".

### What it changes for Ori (Mac Studio)
Late frames (present interval > 33 ms) per ~35 s gameplay window (20 s standing, then 10 s of
running left and right), three alternating launches per arm, two windows each:

| | > 33 ms per window | > 50 ms total | worst | fps | game CPU |
|---|---|---|---|---|---|
| Game Mode on (this runtime) | 7, 2, 6, 0, 4, 2 (21) | 8 | 59 ms | 60.2-60.4 | 68-70% |
| Game Mode off (0.13) | 6, 0, 6, 1, 4, 4 (21) | 5 | 57 ms | 60.1-60.4 | 69-72% |

No difference on the Studio: full screen with the sidecar already leaves Ori at about 3-4 late
frames per window, nearly all while running into new ground, and the Studio has plenty of spare CPU
and GPU (GPU 2.8 ms a frame). One visible effect: with Game Mode on, helper programs started in the
background during gameplay (`wclick.exe`, which sends the keys) took about 1.2 s to start instead of
about 0.8 s, consistent with Game Mode putting background work behind the game. Where Game Mode
should matter more: the M1 MacBook (less headroom, background apps competing) and Bluetooth
controllers (doubled polling rate; not tested, the DualShock 4 was not connected).

## Game fixes: per-program environment (2026-11-28)
Why: some games need environment variables that must not be bottle-wide. God of War Ragnarök
(Steam 2322010, `GoWR.exe`) needs `ROSETTA_ADVERTISE_AVX=1` in its Unix environment (else "AVX2 /
F16C / FMA not supported") and `SteamDeck=1` in its Windows environment (else Sony's PsPcSdk.dll
finds ntdll's `wine_get_version` and `scePsPcInitialize` fails 0x8a800111; with it the game skips
the SDK and links the PSN account in the browser), NOTES.md 2026-11-28. Bottle-wide `SteamDeck=1`
would put every game on its Steam Deck path, and Steam, not Gamify, starts the game.

### How
- **Runtime** (`src/patches/kernelbase-appdefaults-environment.patch`, kernelbase
  `create_process_params`, which every CreateProcess*/WinExec/ShellExecute launch goes through):
  the values of `HKCU\Software\Wine\AppDefaults\<app.exe>\Environment` are merged into the new
  process's environment block: after an ANSI block (`CreateProcessA` without
  `CREATE_UNICODE_ENVIRONMENT`) was converted to Unicode, and on a copy of the parent's own
  environment when `lpEnvironment` is NULL. REG_SZ sets the variable, REG_EXPAND_SZ is expanded
  first against the new block (an undefined `%X%` stays literal, as on Windows), an empty value
  removes the variable. `<app.exe>` is the file name of the image (case does not matter, like every
  AppDefaults key). Unix-side variables are spelled `__CX_UNIX_<name>`: CW Hack 24717 in ntdll's
  `spawn_process` copies them into the child's Unix environment as `<name>` before the exec, where
  Rosetta reads `ROSETTA_ADVERTISE_AVX`; there is no second promotion path. (24717 checks the
  second character after the prefix, so a one-character `<name>` is not promoted.) An empty
  `__CX_UNIX_X` removes only the Windows variable: the Unix `X` the child inherits stays. Each
  variable set is logged as `fixme:process:get_app_environment Gamify: L"GoWR.exe" gets
  L"SteamDeck"=L"1"` (visible with Debugging mode, which has `fixme+all`). An older runtime ignores
  the key.
- **CrossCore** (`cli/Sources/CrossCore/GameFixes.swift`): `GameFixes.all`, the built-in table keyed
  by exe name (with the Steam app id for display), first entry `GoWR.exe` -> `SteamDeck=1`,
  `__CX_UNIX_ROSETTA_ADVERTISE_AVX=1`. The user's own variables are `BottleConfig.exeEnvironment`
  (cross.json `"exeEnvironment": {"Game.exe": {"KEY": "value"}}`, "" = remove KEY from the
  program, also a built-in fix's). `ExeEnvironment.entries` merges both (the user's wins, names
  compared without case). `Runtime.applyPerformance` (before every launch: `runExe`, `steam`, so
  starting Steam from the app is enough) keeps the registry equal to that list
  (`exeEnvironmentRegistry`): a key whose values differ in user.reg is deleted and written again
  (so dropped values go too), keys of programs without variables are deleted. **Gamify owns every
  `AppDefaults\<exe>\Environment` key of its bottles**: edit them with `cross bottle env`, not
  regedit. user.reg lags a running wineserver by up to ~30 s, so right after a change a launch may
  write a key again (harmless).
- **First process of a launch** (`cross run`, a Programs row, an installer): Wine starts it without
  CreateProcess, so `Runtime.environment(for:base:exe:)` puts its variables into the Unix
  environment (`__CX_UNIX_X=v` as `X=v`, `KEY=` removes KEY), from which Wine builds the Windows
  one; this half also works on older runtimes. As for the performance variables, a variable the
  caller of `cross` sets wins. `steam(in:)` passes no exe, so Steam itself never gets a game's
  variables.

### CLI
```
cross fixes                                    the built-in table (exe, game, variables, reason)
cross bottle env <name>                        the per-program variables of the bottle (fixes + yours)
cross bottle env <name> <exe> KEY=VALUE ...    set your own (over a fix's), written to the registry now
cross bottle env <name> <exe> KEY=             forget yours (a fix's KEY applies again)
cross bottle env <name> <exe> --unset KEY      remove KEY from the program's environment, a fix's too
cross env <name> [<exe>]                       with <exe>: the environment of that program as a first process
cross bottle show <name>                       per-program environment (...):
                                                 GoWR.exe  __CX_UNIX_ROSETTA_ADVERTISE_AVX=1 SteamDeck=1  (game fix: God of War Ragnarök (Steam 2322010))
                                                 note: the winecx-full runtime does not read them for programs other programs start, ...
```
`cross debug export` adds `gamify/exe-environment.txt` (wanted vs. what user.reg holds, and whether
the runtime's kernelbase reads the key); `bottle-show.txt` has the lines above.

### App
No setting: the fixes apply by themselves. Under the Performance box (unchanged) a one-line
`GameFixesRow` names the fixes of games installed in the bottle (by Steam app id, from the
appmanifest files) and the programs with the user's own variables, with the variables in the hover
help (`HelpText.gameFixes`, or `gameFixesOldRuntime` when the runtime lacks the patch). Nothing is
shown in a bottle without such a game.

### Verified (2026-11-28, Mac Studio M4 Max, macOS 27.2, `runtimes/winecx-full-exeenv` through a test CROSS_ROOT whose runtimes/winecx-full points at it, scratch bottle `envtest` in the session scratchpad)
`src/envprobe` (64- and 32-bit) reports `SteamDeck`, a few test variables and cpuid's
AVX/F16C/FMA/AVX2 bits; copies named `GoWR.exe` (the built-in fix), `other.exe` (`cross bottle env`:
`KEEP_ME=yes`, `--unset REMOVE_ME`) and parents `parent64.exe` / `parent32.exe`. The bottle has
`avx off`.

| Launch | Child gets |
|---|---|
| `cross cmd envtest /c start /wait GoWR.exe` (64-bit cmd, NULL block) | `SteamDeck=1`, AVX=F16C=FMA=AVX2=1 |
| same, `other.exe` | no SteamDeck, AVX 0, `KEEP_ME=yes` |
| `parent64 unicode other.exe` (explicit Unicode block with `REMOVE_ME=1`, `SteamDeck=0`) | `REMOVE_ME` removed, `KEEP_ME=yes`, `SteamDeck=0` kept, `PROBE_BLOCK=unicode` |
| `parent64 ansi GoWR.exe` (explicit ANSI block) | `SteamDeck=1` over the block's 0, AVX 1, `REMOVE_ME=1` kept |
| `parent32 inherit/ansi/unicode GoWR.exe` (i386 kernelbase, as 32-bit Steam) | `SteamDeck=1`, AVX 1 in all three |
| `parent64 inherit gowr32.exe` (own `SteamDeck=1`, 32-bit child) | `SteamDeck=1` |
| REG_EXPAND_SZ `EXPANDED=%PROBE_BLOCK%-x` on other.exe | `unicode-x` / `ansi-x` (expanded against the child's block); `%PROBE_BLOCK%-x` with an inherited block without it |
| `cross run envtest GoWR.exe` (first process) | `SteamDeck=1`, AVX 1; with `SteamDeck=caller` in the caller's environment: `caller` |
| `cross run parent64.exe` (no entry) -> child GoWR.exe | parent nothing, child `SteamDeck=1`, AVX 1 |
| the parents themselves (no key) | nothing, AVX 0 |
| stock 0.15 runtime, same bottle and keys, all CreateProcess paths | nothing, AVX 0 (key ignored); `cross run GoWR.exe` still `SteamDeck=1`, AVX 1; `bottle show` prints the note |

Registry upkeep: GoWR.exe's key deleted and a foreign `stale.exe\Environment` added with regedit,
then a `cross run`: GoWR.exe's key back, `stale.exe\Environment` deleted. Forgetting a program's
last own variable deletes its key (the child then gets nothing); `--unset SteamDeck` on GoWR.exe
removes it from GoWR.exe (AVX stays) and `SteamDeck=` restores the fix. `cross env envtest
GoWR.exe` has `SteamDeck=1` and `ROSETTA_ADVERTISE_AVX=1`, `cross env envtest` neither; `--unset
MTL_HUD_ENABLED` on other.exe drops the bottle's `MTL_HUD_ENABLED=0` from `cross env envtest
other.exe` only. A new bottle on the patched runtime boots (wineboot) normally.
**Not tested here:** God of War Ragnarök itself (below), the app's row on screen, the M1.

### Steam Input (`GameFix.steamInput`, 2026-11-29)
On its Steam Deck path God of War Ragnarök reads the controller only through Steam Input's API
(action sets). With no per-game value in Steam (the default for a PlayStation pad) Steam's
controller.txt said `No cached sticky mapping in GetActionSetHandle. Native Steam Controller support
won't work.` and `Loaded Config for Local Override Path for App ID 2322010, Controller 0:
controller_base/empty.vdf`: Steam found the USB DualShock 4 (`054c 09cc`, XInput slot 0) but gave
the game an empty layout, so the game saw no controller. With Steam Input forced on (Properties >
Controller > Enable Steam Input, i.e. `UserLocalConfigStore/apps/2322010/UseSteamControllerConfig
"2"` in `userdata/<account>/config/localconfig.vdf`) Steam fetched the game's official layout
(`Loaded Config for Local Selection Path ... steamapps\workshop\content\241100\3324037238\...`), the
"sticky mapping" lines were gone and the game showed PlayStation button prompts and played with the
pad. A fix with `steamInput: true` (GoWR's) makes `Runtime.steam(in:)` write that value into every
account's localconfig.vdf while Steam is not running (Steam holds the file in memory and writes it
back when it quits), only for a game without a value (the user may have chosen otherwise in Steam).
`Steam.forcingSteamInput` only inserts lines (an app block, or the key in an existing one, or an
`apps` block), so the rest of the file stays byte for byte; checked on synthetic files (no `apps`,
app block without the key, app with `"0"` = untouched, no `UserLocalConfigStore` = untouched,
escaped strings) and on the user's real file (the result equals the hand edit that worked; a second
pass changes nothing). `cross fixes`, `bottle show` and the app's hover help say "Steam Input on".

### God of War Ragnarök played (2026-11-29, Mac Studio M4 Max, 3440x1440 60 Hz, user's bottle `Steam`, `runtimes/winecx-full-exeenv` through a test CROSS_ROOT)
Launched from Steam's library with the built-in fix (+ `__CX_UNIX_MTL_HUD_ENABLED=1`,
`__CX_UNIX_MTL_HUD_LOG_ENABLED=1` as the user's own variables for the measurement, which also showed
that `__CX_UNIX_` variables override the bottle's `MTL_HUD_ENABLED=0`): first-run image calibration,
main menu, the opening, the sled ride and the first forest fight, ~34 min played by the user with a
USB DualShock 4. Metal HUD log over the first 30 min: 107,843 frames, 59.9 fps (vsync 60), 0.1% of
present intervals > 20 ms, one > 33 ms (50 ms), GPU 13.8 ms/frame mean (12-15.8 in gameplay),
game CPU 140-230% (the bottle's `cpus = 3` never bound), 12-14.7 GB resident, autosaves written, no
errors in the launch log, clean exit (Steam logged "Game process removed"). Graphics preset not
checked (the game's settings file is binary).
The PSN account was not linked: for this session the game's own network was blocked with the
user's variable `http_proxy=http://127.0.0.1:9` (Wine's winhttp reads it), after which the game
went straight to the menu instead of "Waiting for response from authentication server". That is a
test setup, not part of the fix: with the fix alone the game waits for the browser link once.
Two Steam traps on the way: killing GoWR.exe from the shell made Steam abort ("fatal stalled
cross-thread pipe"), and after two of the user's exits Steam never logged "Game process removed",
so it ignored the next launch until it was restarted.
