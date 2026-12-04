import Foundation

/// How Wine implements Windows synchronisation objects (events, mutexes, semaphores).
/// Both keep them out of the wineserver round trip; msync uses Mach semaphores and ulock
/// waits, esync file descriptors (on macOS: a pipe pair per object, polled with poll()).
/// Our wineserver supports both ("msync: up and running"). `auto` is the default and
/// resolves to msync (`SyncMode.automatic`): measured on Dishonored 2 (2026-10-24), esync
/// put 36-57% of the game's CPU samples inside ntdll's wait path, msync 18%, and the
/// frame drops went with it. CrossOver's own macOS default is msync too.
public enum SyncMode: String, Codable, CaseIterable {
    case auto
    case esync
    case msync

    /// What `auto` means today.
    public static let automatic: SyncMode = .msync

    /// The mode a process really gets: never `auto`.
    public var effective: SyncMode { self == .auto ? SyncMode.automatic : self }

    /// "auto (msync)", "esync", "msync".
    public var text: String { self == .auto ? "auto (\(effective.rawValue))" : rawValue }
}

/// What 32-bit (i386) programs run their x87 floating point on. Rosetta 2 emulates x87 in
/// software, ~97x slower than SSE (NOTES 2026-11-06): 32-bit Unity 5/Mono games (Ori and the
/// Blind Forest DE) do all their C# float math in x87 and stutter. `sidecar` starts every
/// i386 process under x87sidecar (github.com/athei/x87sidecar, MIT, runtimes/x87sidecar),
/// whose hook in Rosetta's translator turns x87 into ARM64 code computed in binary64 instead
/// of 80-bit; it needs a runtime whose ntdll carries src/patches/loader-rosetta-x87.patch
/// (`Runtime.x87Sidecar`). 64-bit programs never use x87 for float math and are unaffected.
public enum X87Mode: String, Codable, CaseIterable {
    case off
    case sidecar
}

/// A screen size programs in a bottle see instead of the Mac's own: "2560x1440" in cross.json and
/// on the command line.
public struct ScreenSize: Codable, Equatable, Hashable {
    public let width: Int
    public let height: Int

    /// win32u takes 320x200 and up; a size that does not fit the Mac's screen is ignored there.
    public init?(width: Int, height: Int) {
        guard (320...16384).contains(width), (200...16384).contains(height) else { return nil }
        self.width = width
        self.height = height
    }

    /// "2560x1440" (also "2560X1440" and "2560×1440").
    public init?(_ text: String) {
        let parts = text.lowercased().replacingOccurrences(of: "×", with: "x")
            .split(separator: "x", omittingEmptySubsequences: false)
        guard parts.count == 2, let w = Int(parts[0]), let h = Int(parts[1]) else { return nil }
        self.init(width: w, height: h)
    }

    public var text: String { "\(width)x\(height)" }

    public init(from decoder: Decoder) throws {
        let text = try decoder.singleValueContainer().decode(String.self)
        guard let size = ScreenSize(text) else {
            throw DecodingError.dataCorrupted(.init(codingPath: decoder.codingPath, debugDescription: "not a screen size: \(text)"))
        }
        self = size
    }

    public func encode(to encoder: Encoder) throws {
        var c = encoder.singleValueContainer()
        try c.encode(text)
    }

    /// The 16:9 sizes the app offers, largest first.
    public static let wide: [ScreenSize] = [(3840, 2160), (2560, 1440), (1920, 1080), (1600, 900), (1280, 720)]
        .compactMap { ScreenSize(width: $0.0, height: $0.1) }

    /// The 16:9 sizes that fit a screen of `width` x `height` and are not that screen itself.
    public static func wideChoices(fittingWidth width: Int, height: Int) -> [ScreenSize] {
        wide.filter { $0.width <= width && $0.height <= height && !($0.width == width && $0.height == height) }
    }
}

/// Per-bottle performance settings, `performance` in cross.json. Every field has a
/// default, so a cross.json without the key (or with only some fields) loads unchanged.
/// Mapping (docs/app.md "Performance settings"): environment variables through
/// `environment(graphics:)`, applied by `Runtime.environment(for:)`; files and registry
/// values through `Runtime.applyPerformance(to:)`. Everything applies to programs
/// started afterwards.
public struct PerformanceSettings: Codable, Equatable {
    /// Format of the stored block. 1 (no `version` key): written by 0.7/0.8, whose default
    /// sync was esync and which wrote every field, so an explicit "esync" there is the old
    /// default, not a choice: it loads as `auto`. 2: `sync` is what the user picked.
    public var version: Int = PerformanceSettings.currentVersion
    public static let currentVersion = 2
    /// WINEESYNC=1 or WINEMSYNC=1 (exactly one), from `sync.effective`.
    public var sync: SyncMode = .auto
    /// D3DMetal: DLSS calls go to Apple's MetalFX bridge (nvngx.dll), the adapter reports an
    /// NVIDIA vendor id (Streamline-based games require NVIDIA). DXMT: DXMT_ENABLE_NVEXT=1
    /// (its own NGX shim -> MetalFX temporal scaler). wined3d/DXVK: no effect.
    public var metalfx: Bool = true
    /// ROSETTA_ADVERTISE_AVX=1: Rosetta reports AVX/AVX2 in cpuid.
    public var avx: Bool = false
    /// WINENCPU=<n>: programs see n processors (CW HACK 24711 in ntdll: GetSystemInfo,
    /// GetActiveProcessorCount and the affinity masks); nil: all of the Mac's. ntdll ignores
    /// a value of at least the real count. Engines that keep one busy-waiting worker thread per
    /// core (Unity 5.3) spin each at ~90% in gameplay under Rosetta: Ori and the Blind Forest DE
    /// burned ~13 cores uncapped vs ~1 at cpus=3 (0 audio underruns, same frame rate, since it is
    /// main-thread/x87 bound, so cores do not raise it).
    public var cpus: Int?
    /// ROSETTA_X87_PATH=<runtimes/x87sidecar/x87sidecar> with `sidecar`, when the runtime can
    /// use it (`environment(graphics:x87Sidecar:)`); `off`: Rosetta's own x87 emulation.
    public var x87: X87Mode = .off
    /// D3DM_SUPPORT_DXR=1/0; nil leaves D3DMetal's default (on for M3 and later).
    public var raytracing: Bool?
    /// D3DM_MAX_FPS; nil: no cap.
    public var maxFPS: Int?
    /// MTL_HUD_ENABLED=1: Apple's Metal performance HUD.
    public var hud: Bool = false
    /// HKCU\Software\Wine\Mac Driver\RetinaMode: native pixels instead of half the
    /// backing resolution scaled up by Core Animation.
    public var retina: Bool = false
    /// HKCU\Software\Wine\Mac Driver\LeftOptionIsAlt + RightOptionIsAlt: the Option keys
    /// are Windows' Alt (lean in Wolfenstein II, Alt+Enter). Wine's own default sends nothing
    /// for Option and makes Command the Alt key; with this on, both are Alt.
    public var optionAlt: Bool = true
    /// HKCU\Software\Wine\Mac Driver\ASCIIKeyboardLayout (src/patches/winemac-ascii-keyboard-layout.patch):
    /// when the selected macOS layout cannot type Latin letters (Hebrew, Russian, Arabic,
    /// Greek...), Windows programs get the ASCII-capable layout next to it (ABC, U.S.).
    /// Games that resolve bindings by key name lose every letter key otherwise (Wolfenstein II
    /// dropped W/A/S/D/R and saved its bindings without them). AZERTY, QWERTZ and other
    /// Latin layouts are kept. Typing in Hebrew etc. inside Windows programs needs it off.
    public var latinLayout: Bool = true
    /// D3DM_VENDOR_ID override; nil: 0x10DE (NVIDIA) while `metalfx` is on, else D3DMetal's own.
    public var vendorID: UInt32?
    /// WINEEMULATEDMODE=<width>x<height> (src/patches/win32u-emulated-mode.patch): programs see a
    /// screen of this size, the Mac's display keeps its mode and a full-screen window is stretched
    /// over it; nil: the Mac's screen. For a 16:9 Steam Link / Remote Play picture from an
    /// ultrawide monitor (docs/steam-link.md). The size is fixed by the first program started in
    /// the bottle, so it changes when everything in the bottle has quit.
    public var screen: ScreenSize?
    /// Steam only. Off: steam.exe gets -nobigpicture and stays in its desktop window when a Steam
    /// Link client connects; Big Picture is slow under Wine and Rosetta.
    public var bigPicture: Bool = true

    public init() {}

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        let stored = try c.decodeIfPresent(Int.self, forKey: .version) ?? 1
        sync = try c.decodeIfPresent(SyncMode.self, forKey: .sync) ?? .auto
        if stored < 2 && sync == .esync { sync = .auto }   // 0.7/0.8 wrote their default
        version = PerformanceSettings.currentVersion
        metalfx = try c.decodeIfPresent(Bool.self, forKey: .metalfx) ?? true
        avx = try c.decodeIfPresent(Bool.self, forKey: .avx) ?? false
        cpus = try c.decodeIfPresent(Int.self, forKey: .cpus)
        x87 = try c.decodeIfPresent(X87Mode.self, forKey: .x87) ?? .off
        raytracing = try c.decodeIfPresent(Bool.self, forKey: .raytracing)
        maxFPS = try c.decodeIfPresent(Int.self, forKey: .maxFPS)
        hud = try c.decodeIfPresent(Bool.self, forKey: .hud) ?? false
        retina = try c.decodeIfPresent(Bool.self, forKey: .retina) ?? false
        optionAlt = try c.decodeIfPresent(Bool.self, forKey: .optionAlt) ?? true
        latinLayout = try c.decodeIfPresent(Bool.self, forKey: .latinLayout) ?? true
        vendorID = try c.decodeIfPresent(UInt32.self, forKey: .vendorID)
        // a size this build cannot read (hand-edited cross.json) is no size, not a broken bottle
        screen = (try? c.decodeIfPresent(String.self, forKey: .screen)).flatMap { $0 }.flatMap(ScreenSize.init)
        bigPicture = try c.decodeIfPresent(Bool.self, forKey: .bigPicture) ?? true
    }

    public static let nvidiaVendorID: UInt32 = 0x10DE

    /// The processors this Mac has (`cpus` nil means all of them).
    public static var hostCPUs: Int { ProcessInfo.processInfo.activeProcessorCount }

    /// The vendor id D3DMetal is told to report, nil when it reports its own (0x1002).
    public func effectiveVendorID(graphics: Graphics) -> UInt32? {
        guard graphics == .d3dmetal else { return nil }
        return vendorID ?? (metalfx ? PerformanceSettings.nvidiaVendorID : nil)
    }

    public static func hex(_ id: UInt32) -> String { String(format: "0x%04X", id) }

    /// "0x10DE", "10de" or decimal "4318".
    public static func parseVendorID(_ text: String) -> UInt32? {
        let t = text.trimmingCharacters(in: .whitespaces).lowercased()
        if t.hasPrefix("0x") { return UInt32(t.dropFirst(2), radix: 16) }
        if t.contains(where: { "abcdef".contains($0) }) { return UInt32(t, radix: 16) }
        return UInt32(t)
    }

    /// Variables these settings decide: a value sets it, nil removes it. D3DMetal's own
    /// variables are only set for D3DMetal bottles. `x87Sidecar` is the binary the bottle's
    /// runtime can start i386 processes under (`Runtime.x87Sidecar`), nil when it cannot:
    /// then `x87 = sidecar` sets nothing and the runtime behaves as without the setting.
    public func environment(graphics: Graphics, x87Sidecar: URL? = nil) -> [String: String?] {
        let d3dmetal = graphics == .d3dmetal
        var env: [String: String?] = [
            "WINEESYNC": sync.effective == .esync ? "1" : nil,
            "WINEMSYNC": sync.effective == .msync ? "1" : nil,
            "ROSETTA_ADVERTISE_AVX": avx ? "1" : nil,
            "WINENCPU": nil,
            "ROSETTA_X87_PATH": x87 == .sidecar ? x87Sidecar?.path : nil,
            "MTL_HUD_ENABLED": hud ? "1" : "0",
            "D3DM_ENABLE_METALFX": d3dmetal && metalfx ? "1" : nil,
            "D3DM_VENDOR_ID": effectiveVendorID(graphics: graphics).map(PerformanceSettings.hex),
            "D3DM_SUPPORT_DXR": nil,
            "D3DM_MAX_FPS": nil,
            // DXMT's NVIDIA extensions: nvapi + its NGX shim (DLSS -> MetalFX temporal scaler)
            "DXMT_ENABLE_NVEXT": graphics == .dxmt && metalfx ? "1" : nil,
            "WINEEMULATEDMODE": screen?.text,
        ]
        if d3dmetal, let raytracing { env["D3DM_SUPPORT_DXR"] = raytracing ? "1" : "0" }
        if d3dmetal, let maxFPS, maxFPS > 0 { env["D3DM_MAX_FPS"] = String(maxFPS) }
        if let cpus, cpus > 0 { env["WINENCPU"] = String(cpus) }
        return env
    }

    /// Both sync variables are one choice: a caller that sets either keeps both as it gave them.
    public static let syncVariables: Set<String> = ["WINEESYNC", "WINEMSYNC"]
}

// MARK: - x87sidecar

extension Runtime {
    /// runtimes/x87sidecar (scripts/build-x87sidecar.sh): the x87sidecar binary + LICENSE.
    public var x87SidecarHome: URL { project.runtimes.appendingPathComponent("x87sidecar") }
    public var x87SidecarBinary: URL { x87SidecarHome.appendingPathComponent("x87sidecar") }

    /// Whether this runtime's ntdll starts i386 processes through ROSETTA_X87_PATH
    /// (src/patches/loader-rosetta-x87.patch): its ntdll.so names the handshake variable.
    public var hasX87SidecarLoader: Bool {
        Runtime.file(unixDir.appendingPathComponent("ntdll.so"), contains: "X87_SIDECAR_BOOTSTRAP")
    }

    /// Whether a runtime file carries a patch, told by a string the patch adds to it. Read once
    /// per file (path, size and date) and string, so a rebuilt runtime is looked at again.
    static func file(_ url: URL, contains marker: String) -> Bool {
        guard let attrs = try? FileManager.default.attributesOfItem(atPath: url.path) else { return false }
        let key = "\(url.path)|\(attrs[.size] ?? 0)|\((attrs[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0)|\(marker)"
        Runtime.markerLock.lock()
        defer { Runtime.markerLock.unlock() }
        if let known = Runtime.markerCache[key] { return known }
        let found = (try? Data(contentsOf: url, options: .mappedIfSafe))
            .map { $0.range(of: Data(marker.utf8)) != nil } ?? false
        Runtime.markerCache[key] = found
        return found
    }

    private static var markerCache: [String: Bool] = [:]
    private static let markerLock = NSLock()

    /// Whether this runtime's win32u reads WINEEMULATEDMODE (src/patches/win32u-emulated-mode.patch).
    public var hasEmulatedMode: Bool {
        Runtime.file(unixDir.appendingPathComponent("win32u.so"), contains: "WINEEMULATEDMODE")
    }

    /// Why the `screen` setting does nothing in a bottle on this runtime, nil when it works.
    public var screenProblem: String? {
        hasEmulatedMode ? nil : "the \(name) runtime cannot give programs another screen size (it needs a runtime built with win32u-emulated-mode.patch)"
    }

    /// The sidecar bottles with `x87 = sidecar` run their i386 processes under: nil unless this
    /// runtime carries the loader patch and runtimes/x87sidecar holds the binary.
    public var x87Sidecar: URL? {
        guard FileManager.default.isExecutableFile(atPath: x87SidecarBinary.path), hasX87SidecarLoader else { return nil }
        return x87SidecarBinary
    }

    /// Why `x87 = sidecar` does nothing in a bottle on this runtime, nil when it works.
    public var x87SidecarProblem: String? {
        if !hasX87SidecarLoader { return "the \(name) runtime cannot start programs under x87sidecar (it needs a runtime built with loader-rosetta-x87.patch)" }
        if !FileManager.default.isExecutableFile(atPath: x87SidecarBinary.path) { return "x87sidecar is not installed (\(x87SidecarBinary.path))" }
        return nil
    }
}

// MARK: - Files and registry

extension Runtime {
    /// Apple ships the DLSS bridge as nvngx-on-metalfx.{dll,so}; games load nvngx.dll.
    /// Adds x86_64-windows/nvngx.dll (a copy) and x86_64-unix/nvngx.so (a symlink to
    /// libd3dshared.dylib, like the other .so files: copies crash D3DMetal,
    /// docs/d3dmetal3.md) next to Apple's names. Idempotent; returns what it did.
    @discardableResult
    public func ensureNVNGXNames() throws -> [String] {
        let fm = FileManager.default
        var done: [String] = []
        let win = d3dmetalHome.appendingPathComponent("x86_64-windows")
        let dll = win.appendingPathComponent("nvngx.dll")
        let appleDLL = win.appendingPathComponent("nvngx-on-metalfx.dll")
        if !fm.fileExists(atPath: dll.path), fm.fileExists(atPath: appleDLL.path) {
            try fm.copyItem(at: appleDLL, to: dll)
            done.append("added \(dll.path)")
        }
        let unix = d3dmetalHome.appendingPathComponent("x86_64-unix")
        let so = unix.appendingPathComponent("nvngx.so")
        let shared = "libd3dshared.dylib"
        if fm.fileExists(atPath: unix.appendingPathComponent(shared).path),
           (try? fm.destinationOfSymbolicLink(atPath: so.path)) != shared {
            if fm.fileExists(atPath: so.path) || Bottle.isSymlink(so) { try fm.removeItem(at: so) }
            try fm.createSymbolicLink(atPath: so.path, withDestinationPath: shared)
            done.append("linked \(so.path) -> \(shared)")
        }
        return done
    }

    public static let ngxKey = "HKEY_LOCAL_MACHINE\\Software\\NVIDIA Corporation\\Global\\NGXCore"
    public static let ngxPath = "C:\\windows\\system32"
    public static let macDriverKey = "HKEY_CURRENT_USER\\Software\\Wine\\Mac Driver"

    /// The graphics backend a process in `bottle` gets (WINECX_GRAPHICS wins over cross.json).
    public func graphics(for bottle: Bottle, base: [String: String] = ProcessInfo.processInfo.environment) throws -> Graphics {
        guard let override = base["WINECX_GRAPHICS"], !override.isEmpty else { return bottle.config.graphics }
        guard let g = Graphics(rawValue: override) else {
            throw CrossError("unknown WINECX_GRAPHICS='\(override)' (\(Graphics.list))")
        }
        return g
    }

    /// What a D3DMetal bottle does with 32-bit DirectX 10/11 (WINECX_GRAPHICS32 wins over
    /// cross.json, like WINECX_GRAPHICS). `d3dmetalFallbacks` says what is really used.
    public func graphics32(for bottle: Bottle, base: [String: String] = ProcessInfo.processInfo.environment) throws -> Graphics32 {
        guard let override = base["WINECX_GRAPHICS32"], !override.isEmpty else { return bottle.config.graphics32 }
        guard let g = Graphics32(rawValue: override) else {
            throw CrossError("unknown WINECX_GRAPHICS32='\(override)' (\(Graphics32.list))")
        }
        return g
    }

    /// What a D3DMetal bottle does with DirectX 9 (WINECX_GRAPHICS9 wins over cross.json).
    public func graphics9(for bottle: Bottle, base: [String: String] = ProcessInfo.processInfo.environment) throws -> Graphics9 {
        guard let override = base["WINECX_GRAPHICS9"], !override.isEmpty else { return bottle.config.graphics9 }
        guard let g = Graphics9(rawValue: override) else {
            throw CrossError("unknown WINECX_GRAPHICS9='\(override)' (\(Graphics9.list))")
        }
        return g
    }

    /// Puts in place what the bottle's performance settings need beyond environment
    /// variables: with MetalFX on (D3DMetal bottles) the runtime's nvngx names,
    /// nvngx.dll + nvapi64.dll in system32 and NGXCore\FullPath; and the Mac Driver values
    /// (RetinaMode, LeftOptionIsAlt/RightOptionIsAlt, ASCIIKeyboardLayout); and the per-program
    /// environment keys of the game fixes and `cross bottle env` (`exeEnvironmentRegistry`).
    /// Cheap when nothing is missing (file checks and a look at user.reg/system.reg), so
    /// it runs before every launch (`runExe`, `steam`), at create and on a settings
    /// change. Needs an initialised prefix (after wineboot); returns what it changed.
    /// `force` writes the registry values without looking at the files first: a running
    /// wineserver saves them only later, so right after a change they can be stale (a
    /// settings change passes it; a launch does not need it).
    @discardableResult
    public func applyPerformance(to bottle: Bottle, force: Bool = false,
                                 base: [String: String] = ProcessInfo.processInfo.environment) throws -> [String] {
        let fm = FileManager.default
        let system32 = bottle.driveC.appendingPathComponent("windows/system32")
        guard fm.fileExists(atPath: system32.path),
              fm.fileExists(atPath: bottle.prefix.appendingPathComponent("system.reg").path) else { return [] }
        let perf = bottle.config.performance
        var done: [String] = []
        var values: [Store.RegistryValue] = []
        let graphics = try graphics(for: bottle, base: base)
        done += try prepareBackend(graphics, bottle: bottle)
        for fallback in try d3dmetalFallbacks(for: bottle, graphics: graphics, base: base).backends {
            done += try prepareBackend(fallback, bottle: bottle, afterD3DMetal: true)
        }
        if graphics == .d3dmetal && perf.metalfx {
            do {
                done += try ensureNVNGXNames()
            } catch {
                warn("cannot add nvngx.dll/nvngx.so to \(d3dmetalHome.path): \(error)")
            }
            let win = d3dmetalHome.appendingPathComponent("x86_64-windows")
            for name in ["nvngx.dll", "nvapi64.dll"] {
                let target = system32.appendingPathComponent(name)
                let source = win.appendingPathComponent(name)
                guard !fm.fileExists(atPath: target.path) else { continue }
                guard fm.fileExists(atPath: source.path) else {
                    warn("\(source.path) is missing; DLSS through MetalFX needs it")
                    continue
                }
                try fm.copyItem(at: source, to: target)
                done.append("copied \(name) into system32")
            }
            if force || Registry.value(in: bottle, key: Runtime.ngxKey, name: "FullPath")?.lowercased() != Runtime.ngxPath.lowercased() {
                values.append(Store.RegistryValue(key: Runtime.ngxKey, name: "FullPath", data: Runtime.ngxPath))
            }
        }
        // Mac Driver switches; a missing value is Wine's default (off for all of these).
        let macDriverSwitches: [(name: String, on: Bool)] = [
            ("RetinaMode", perf.retina),
            ("LeftOptionIsAlt", perf.optionAlt), ("RightOptionIsAlt", perf.optionAlt),
            ("ASCIIKeyboardLayout", perf.latinLayout),
        ]
        for s in macDriverSwitches {
            let isOn = Registry.value(in: bottle, key: Runtime.macDriverKey, name: s.name).map(Registry.isTrue) ?? false
            if force || isOn != s.on {
                values.append(Store.RegistryValue(key: Runtime.macDriverKey, name: s.name, data: s.on ? "Y" : "N"))
            }
        }
        let exeEnv = exeEnvironmentRegistry(for: bottle, force: force)
        if !values.isEmpty || !exeEnv.delete.isEmpty || !exeEnv.values.isEmpty {
            try applyRegistry(values + exeEnv.values, deleting: exeEnv.delete, in: bottle, base: base)
            done += values.map { "set \($0.key)\\\($0.name) = \($0.data)" } + exeEnv.done
        }
        return done
    }

    /// `applyPerformance` before a launch: a failure is reported and the launch goes on.
    func preparePerformance(_ bottle: Bottle, base: [String: String]) {
        do {
            try applyPerformance(to: bottle, base: base)
        } catch {
            warn("performance settings of '\(bottle.name)' not fully applied: \(error)")
        }
    }
}

/// Reads values from a prefix's registry files (system.reg for HKLM, user.reg for HKCU)
/// without starting Wine. The files can lag behind a running wineserver (it saves
/// periodically and on exit), which at worst makes `applyPerformance` write a value again.
enum Registry {
    static func value(in bottle: Bottle, key: String, name: String) -> String? {
        let hives = [("HKEY_LOCAL_MACHINE\\", "system.reg"), ("HKEY_CURRENT_USER\\", "user.reg")]
        guard let (prefix, file) = hives.first(where: { key.hasPrefix($0.0) }) else { return nil }
        let url = bottle.prefix.appendingPathComponent(file)
        guard let data = try? Data(contentsOf: url),
              let text = String(data: data, encoding: .utf8) ?? String(data: data, encoding: .isoLatin1) else { return nil }
        let header = "[" + escape(String(key.dropFirst(prefix.count))).lowercased() + "]"
        let wanted = escape(name).lowercased()
        var inKey = false
        for line in text.split(separator: "\n", omittingEmptySubsequences: false) {
            if line.hasPrefix("[") {
                inKey = line.lowercased().hasPrefix(header)
                continue
            }
            guard inKey, line.hasPrefix("\"") else { continue }
            // "Name"="data" (REG_SZ); other types are not read here
            guard let eq = line.range(of: "\"=\"") else { continue }
            guard line[line.index(after: line.startIndex)..<eq.lowerBound].lowercased() == wanted else { continue }
            var raw = line[eq.upperBound...]
            if raw.hasSuffix("\"") { raw = raw.dropLast() }
            return unescape(String(raw))
        }
        return nil
    }

    /// winemac.drv's IS_OPTION_TRUE: y, Y, t, T or 1.
    static func isTrue(_ value: String) -> Bool {
        guard let c = value.first else { return false }
        return "yYtT1".contains(c)
    }

    private static func escape(_ s: String) -> String {
        s.replacingOccurrences(of: "\\", with: "\\\\")
    }

    static func unescape(_ s: String) -> String {
        s.replacingOccurrences(of: "\\\\", with: "\\").replacingOccurrences(of: "\\\"", with: "\"")
    }
}

// MARK: - Shader cache

/// D3DMetal's shader cache: $(getconf DARWIN_USER_CACHE_DIR)/d3dm/<exe name>/, one folder
/// per executable name (e.g. SplitFiction.exe), shared by every bottle and kept when a
/// bottle moves or is deleted. Apple recommends deleting it when a game stops booting.
public enum ShaderCache {
    public struct Entry: Identifiable, Equatable {
        public let name: String
        public let url: URL
        public let bytes: Int64
        public var id: String { name }
        /// "12 KB", "811.3 MB": the cache folders are often far below a GB.
        public var sizeText: String { ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file) }
    }

    /// The d3dm folder in this user's cache directory (confstr _CS_DARWIN_USER_CACHE_DIR).
    public static var root: URL {
        var buffer = [CChar](repeating: 0, count: Int(PATH_MAX))
        let n = confstr(_CS_DARWIN_USER_CACHE_DIR, &buffer, buffer.count)
        let dir = n > 0 ? String(cString: buffer) : NSTemporaryDirectory()
        return URL(fileURLWithPath: dir).appendingPathComponent("d3dm")
    }

    /// Every cache folder with its size, by name.
    public static func list() -> [Entry] {
        let fm = FileManager.default
        guard let names = try? fm.contentsOfDirectory(atPath: root.path) else { return [] }
        return names.sorted { $0.lowercased() < $1.lowercased() }.compactMap { name in
            let url = root.appendingPathComponent(name)
            var isDir: ObjCBool = false
            guard !name.hasPrefix("."), fm.fileExists(atPath: url.path, isDirectory: &isDir), isDir.boolValue else { return nil }
            return Entry(name: name, url: url, bytes: size(of: url))
        }
    }

    /// The cache folder of an executable (`Game.exe`, a Windows or Mac path to it, case
    /// does not matter), nil when there is none.
    public static func entry(forExe exe: String) -> Entry? {
        let name = exeName(exe).lowercased()
        return list().first { $0.name.lowercased() == name }
    }

    /// The file name D3DMetal keys the cache on: the last component of a Windows or Mac path.
    public static func exeName(_ exe: String) -> String {
        String(exe.split(whereSeparator: { $0 == "\\" || $0 == "/" }).last ?? Substring(exe))
    }

    /// Deletes the executable's cache folder; returns the bytes freed (nil: there was none).
    /// D3DMetal rebuilds it on the next launch (slower first start, shader stutter).
    @discardableResult
    public static func clear(exe: String) throws -> Int64? {
        guard let entry = entry(forExe: exe) else { return nil }
        guard entry.url.deletingLastPathComponent().standardizedFileURL == root.standardizedFileURL else {
            throw CrossError("refusing to delete \(entry.url.path)")
        }
        try FileManager.default.removeItem(at: entry.url)
        return entry.bytes
    }

    private static func size(of dir: URL) -> Int64 {
        var total: Int64 = 0
        let keys: [URLResourceKey] = [.totalFileAllocatedSizeKey, .fileAllocatedSizeKey]
        guard let e = FileManager.default.enumerator(at: dir, includingPropertiesForKeys: keys) else { return 0 }
        for case let url as URL in e {
            let v = try? url.resourceValues(forKeys: Set(keys))
            total += Int64(v?.totalFileAllocatedSize ?? v?.fileAllocatedSize ?? 0)
        }
        return total
    }
}
