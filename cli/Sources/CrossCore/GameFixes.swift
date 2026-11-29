import Foundation

/// One built-in game fix: environment variables one program needs in every bottle.
public struct GameFix: Equatable {
    /// The executable the variables are for, as Windows names it (case does not matter).
    public let exe: String
    public let game: String
    /// For display (`cross fixes`, `bottle show`); the fix is keyed by `exe` only.
    public let steamAppID: Int?
    /// Name -> value. `__CX_UNIX_<name>` variables are for the Unix side (Rosetta, Wine's ntdll).
    public let variables: [String: String]
    /// Why, in one line.
    public let reason: String
    /// Steam Input forced on for `steamAppID` (Steam's Properties > Controller > Enable Steam
    /// Input), written into Steam's own settings when Gamify starts Steam (SteamInputSetting.swift).
    public var steamInput: Bool = false

    /// "God of War Ragnarök (Steam 2322010)".
    public var title: String { steamAppID.map { "\(game) (Steam \($0))" } ?? game }
}

/// Per-program environment variables: Gamify's built-in game fixes (`GameFixes.all`, in every
/// bottle) plus the user's own (`BottleConfig.exeEnvironment`, `cross bottle env`), keyed by
/// executable name. A program gets them two ways (docs/app.md "Game fixes"):
/// - started by another Windows process (Steam starting a game): kernelbase's CreateProcess
///   merges HKCU\Software\Wine\AppDefaults\<exe>\Environment into its environment
///   (src/patches/kernelbase-appdefaults-environment.patch); `Runtime.applyPerformance` keeps
///   those keys equal to this table before every launch (`Runtime.exeEnvironmentRegistry`).
///   `__CX_UNIX_<name>` reaches the child's Unix environment as <name> (CW Hack 24717).
/// - the first process of a launch (`cross run`, a Programs row): Wine starts it without
///   CreateProcess, so `Runtime.environment(for:base:exe:)` puts the variables in its Unix
///   environment (`__CX_UNIX_X` as `X`), from which Wine builds its Windows environment.
/// An empty value removes the variable from the program's environment (a `__CX_UNIX_` one then
/// only stops it from being set; the Unix variable the program inherits stays).
public enum GameFixes {
    public static let all: [GameFix] = [
        // NOTES.md 2026-11-28: "AVX2 / F16C / FMA not supported" without the AVX flag; with it,
        // Sony's PsPcSdk.dll sees ntdll's wine_get_version and scePsPcInitialize fails 0x8a800111.
        // SteamDeck=1 makes the game skip the SDK and link PSN through the browser (what
        // GE-Proton's protonfixes gamefixes-steam/2322010.py sets). Bottle-wide SteamDeck=1 would
        // put every game on its Steam Deck path, hence per program. On that path the game reads
        // the controller through Steam Input's API only: with Steam's default for a PlayStation
        // pad (no per-game value) Steam loaded an empty layout and the game saw no controller;
        // forced on, Steam fetched the game's official layout and the pad worked (2026-11-29).
        GameFix(exe: "GoWR.exe", game: "God of War Ragnarök", steamAppID: 2322010,
                variables: ["SteamDeck": "1", "__CX_UNIX_ROSETTA_ADVERTISE_AVX": "1"],
                reason: "needs AVX2 (Rosetta reports it with ROSETTA_ADVERTISE_AVX=1), and Sony's PlayStation PC SDK quits under Wine unless the game takes its Steam Deck path (SteamDeck=1: link the PSN account in the browser), where it reads controllers through Steam Input only",
                steamInput: true),
    ]

    /// CW Hack 24717's prefix: ntdll copies `__CX_UNIX_<name>=v` of a new process's Windows
    /// environment into its Unix environment as `<name>=v`.
    public static let unixPrefix = "__CX_UNIX_"

    /// The fix for an executable name or a Windows or Mac path to it.
    public static func fix(for exe: String) -> GameFix? {
        let name = exeName(exe).lowercased()
        return all.first { $0.exe.lowercased() == name }
    }

    /// The last component of a Windows or Mac path ("GoWR.exe").
    public static func exeName(_ exe: String) -> String { ShaderCache.exeName(exe) }

    /// Whether `name` can be a variable name (no "=" after the first character, not empty).
    public static func isValidName(_ name: String) -> Bool {
        !name.isEmpty && !name.dropFirst().contains("=") && !name.contains("\0")
    }
}

/// What one program gets in a bottle: its built-in fix's variables with the user's own on top
/// (same name, case does not matter: the user's wins; an empty value removes the variable).
public struct ExeEnvironment: Equatable {
    /// The spelling used for the registry key: the fix's, else the user's.
    public let exe: String
    public let fix: GameFix?
    /// The user's own variables for this program ("" = remove it from the program's environment).
    public let own: [String: String]
    /// Everything together, as written to the registry.
    public let variables: [String: String]

    /// Every program of `config` with variables: built-in fixes first, then the user's own.
    public static func entries(for config: BottleConfig) -> [ExeEnvironment] {
        var result: [ExeEnvironment] = []
        var ownLeft = config.exeEnvironment
        for fix in GameFixes.all {
            let ownKey = ownLeft.keys.first { $0.lowercased() == fix.exe.lowercased() }
            let own = ownKey.flatMap { ownLeft.removeValue(forKey: $0) } ?? [:]
            result.append(ExeEnvironment(exe: fix.exe, fix: fix, own: own, variables: merge(fix.variables, own)))
        }
        for exe in ownLeft.keys.sorted(by: { $0.lowercased() < $1.lowercased() }) where !(ownLeft[exe] ?? [:]).isEmpty {
            let own = ownLeft[exe] ?? [:]
            result.append(ExeEnvironment(exe: exe, fix: nil, own: own, variables: own))
        }
        return result
    }

    /// The entry of one executable (name or path), nil when it has no variables.
    public static func entry(for exe: String, config: BottleConfig) -> ExeEnvironment? {
        let name = GameFixes.exeName(exe).lowercased()
        return entries(for: config).first { $0.exe.lowercased() == name }
    }

    static func merge(_ base: [String: String], _ own: [String: String]) -> [String: String] {
        var result = base
        for (name, value) in own {
            for key in result.keys where key.lowercased() == name.lowercased() { result.removeValue(forKey: key) }
            result[name] = value
        }
        return result
    }

    /// The Unix environment of a first process (Wine builds its Windows environment from it):
    /// name -> value to set, or nil to remove. `__CX_UNIX_X=v` becomes X=v; an empty
    /// `__CX_UNIX_X` sets nothing.
    public var firstProcessVariables: [String: String?] {
        var result: [String: String?] = [:]
        for (name, value) in variables {
            if name.hasPrefix(GameFixes.unixPrefix) {
                let unix = String(name.dropFirst(GameFixes.unixPrefix.count))
                if !unix.isEmpty, !value.isEmpty { result[unix] = .some(value) }
            } else {
                result[name] = value.isEmpty ? .some(nil) : .some(value)
            }
        }
        return result
    }

    /// "A=1 B=2 C=(removed)", sorted by name.
    public static func text(_ variables: [String: String]) -> String {
        variables.keys.sorted { $0.lowercased() < $1.lowercased() }
            .map { variables[$0]!.isEmpty ? "\($0)=(removed)" : "\($0)=\(variables[$0]!)" }
            .joined(separator: " ")
    }
}

extension BottleConfig {
    /// Sets (non-nil) or forgets (nil) the user's own variable `name` of `exe` (a name or path;
    /// an existing entry spelled differently is reused). "" means: remove `name` from the
    /// program's environment, also a built-in fix's.
    public mutating func setExeVariable(exe: String, name: String, value: String?) {
        let exeName = GameFixes.exeName(exe)
        let key = exeEnvironment.keys.first { $0.lowercased() == exeName.lowercased() }
            ?? GameFixes.fix(for: exeName)?.exe ?? exeName
        var vars = exeEnvironment[key] ?? [:]
        for k in vars.keys where k.lowercased() == name.lowercased() { vars.removeValue(forKey: k) }
        if let value { vars[name] = value }
        exeEnvironment[key] = vars.isEmpty ? nil : vars
    }
}

// MARK: - Registry

extension Runtime {
    public static let appDefaultsKey = "HKEY_CURRENT_USER\\Software\\Wine\\AppDefaults"

    /// HKCU\Software\Wine\AppDefaults\<exe>\Environment, the key the kernelbase patch reads.
    public static func exeEnvironmentKey(_ exe: String) -> String { "\(appDefaultsKey)\\\(exe)\\Environment" }

    /// What `applyPerformance` writes so the registry matches `ExeEnvironment.entries`: Gamify
    /// keeps every AppDefaults\<exe>\Environment key of the bottle. A key whose values differ (or
    /// every wanted key, with `force`) is deleted and written again, so values that were dropped
    /// go too; keys of programs without variables are deleted. `removing`: executables whose key
    /// goes even if user.reg does not show it yet (a running wineserver saves it later).
    func exeEnvironmentRegistry(for bottle: Bottle, force: Bool, removing: [String] = [])
        -> (delete: [String], values: [Store.RegistryValue], done: [String]) {
        let wanted = ExeEnvironment.entries(for: bottle.config)
        let present = Registry.exeEnvironments(in: bottle)
        var delete: [String] = [], values: [Store.RegistryValue] = [], done: [String] = []
        for e in wanted {
            let have = present.first { $0.key.lowercased() == e.exe.lowercased() }
            if !force, let have, have.value == e.variables.mapValues(Optional.some) { continue }
            if force || have != nil { delete.append(Runtime.exeEnvironmentKey(have?.key ?? e.exe)) }
            for name in e.variables.keys.sorted() {
                values.append(Store.RegistryValue(key: Runtime.exeEnvironmentKey(e.exe), name: name, data: e.variables[name]!))
            }
            done.append("set \(e.exe)'s environment: \(ExeEnvironment.text(e.variables))")
        }
        var gone = present.keys.filter { exe in !wanted.contains { $0.exe.lowercased() == exe.lowercased() } }
        for exe in removing where !gone.contains(where: { $0.lowercased() == exe.lowercased() })
            && !wanted.contains(where: { $0.exe.lowercased() == exe.lowercased() }) {
            gone.append(exe)
        }
        for exe in gone.sorted() {
            delete.append(Runtime.exeEnvironmentKey(exe))
            done.append("removed \(exe)'s per-program variables")
        }
        return (delete, values, done)
    }

    /// Only the per-program environment keys (`cross bottle env`, the app): with `force` every
    /// wanted key is written again; `removing` as in `exeEnvironmentRegistry`. Launches get the
    /// same through `applyPerformance`. Returns what it changed.
    @discardableResult
    public func applyExeEnvironment(to bottle: Bottle, force: Bool = false, removing: [String] = [],
                                    base: [String: String] = ProcessInfo.processInfo.environment) throws -> [String] {
        guard FileManager.default.fileExists(atPath: bottle.prefix.appendingPathComponent("user.reg").path) else { return [] }
        let r = exeEnvironmentRegistry(for: bottle, force: force, removing: removing)
        guard !r.delete.isEmpty || !r.values.isEmpty else { return [] }
        try applyRegistry(r.values, deleting: r.delete, in: bottle, base: base)
        return r.done
    }

    /// Whether this runtime's kernelbase merges AppDefaults\<exe>\Environment into the programs
    /// CreateProcess starts (src/patches/kernelbase-appdefaults-environment.patch), in both the
    /// 64- and the 32-bit kernelbase.dll (32-bit Steam starts the games). Read once per file
    /// (path, size and date), like `hasX87SidecarLoader`.
    public var hasExeEnvironmentPatch: Bool {
        let marker = Data("AppDefaults\\%s\\Environment".utf16.flatMap { [UInt8($0 & 0xff), UInt8($0 >> 8)] })
        return ["x86_64-windows", "i386-windows"].allSatisfy { arch in
            let dll = dllDir.appendingPathComponent("\(arch)/kernelbase.dll")
            guard let attrs = try? FileManager.default.attributesOfItem(atPath: dll.path) else { return false }
            let key = "\(dll.path)|\(attrs[.size] ?? 0)|\((attrs[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0)"
            Runtime.exeEnvLock.lock()
            defer { Runtime.exeEnvLock.unlock() }
            if let known = Runtime.exeEnvCache[key] { return known }
            let found = (try? Data(contentsOf: dll, options: .mappedIfSafe)).map { $0.range(of: marker) != nil } ?? false
            Runtime.exeEnvCache[key] = found
            return found
        }
    }

    private static var exeEnvCache: [String: Bool] = [:]
    private static let exeEnvLock = NSLock()

    /// Why the registry half does nothing on this runtime, nil when it works.
    public var exeEnvironmentProblem: String? {
        hasExeEnvironmentPatch ? nil : "the \(name) runtime does not read them for programs other programs start, e.g. Steam games (it needs a runtime built with kernelbase-appdefaults-environment.patch); programs Gamify starts itself still get them"
    }
}

extension Bottle {
    /// The per-program environment part of `cross bottle show`: one line per program with
    /// variables (built-in fix and/or the user's own), and a note when the runtime cannot read
    /// the registry half.
    public static func exeEnvironmentLines(_ config: BottleConfig, runtime: Runtime? = nil) -> [String] {
        var lines = ExeEnvironment.entries(for: config).map { e -> String in
            var from: [String] = []
            if let fix = e.fix { from.append("game fix: \(fix.title)" + (fix.steamInput ? ", Steam Input on" : "")) }
            if !e.own.isEmpty { from.append("yours: \(ExeEnvironment.text(e.own))") }
            return "  " + e.exe.padding(toLength: max(12, e.exe.count + 1), withPad: " ", startingAt: 0)
                + ExeEnvironment.text(e.variables) + "  (" + from.joined(separator: "; ") + ")"
        }
        if let problem = runtime?.exeEnvironmentProblem { lines.append("  note: \(problem)") }
        return lines
    }

    /// For `cross debug export`: what the bottle should have and what its user.reg holds under
    /// HKCU\Software\Wine\AppDefaults\<exe>\Environment (user.reg lags a running wineserver).
    public func exeEnvironmentReport(runtime: Runtime?) -> String {
        var lines = ["wanted (built-in game fixes + cross.json exeEnvironment):"]
        lines += Bottle.exeEnvironmentLines(config, runtime: runtime)
        lines.append("")
        lines.append("in user.reg (HKCU\\Software\\Wine\\AppDefaults\\<exe>\\Environment):")
        let present = Registry.exeEnvironments(in: self)
        if present.isEmpty { lines.append("  (none)") }
        for exe in present.keys.sorted() {
            let values = present[exe]!
            lines.append("  \(exe): " + values.keys.sorted().map { "\($0)=" + (values[$0]!.map { "\"\($0)\"" } ?? "(not REG_SZ)") }.joined(separator: " "))
        }
        if let runtime {
            lines.append("")
            lines.append("runtime \(runtime.name): kernelbase reads the key: \(runtime.hasExeEnvironmentPatch ? "yes" : "no")")
        }
        return lines.joined(separator: "\n")
    }
}

extension Registry {
    /// Every HKCU\Software\Wine\AppDefaults\<exe>\Environment key in user.reg: exe -> values.
    /// REG_SZ values are read (nil for any other type, which never matches a wanted value).
    static func exeEnvironments(in bottle: Bottle) -> [String: [String: String?]] {
        let url = bottle.prefix.appendingPathComponent("user.reg")
        guard let data = try? Data(contentsOf: url),
              let text = String(data: data, encoding: .utf8) ?? String(data: data, encoding: .isoLatin1) else { return [:] }
        let head = "[software\\\\wine\\\\appdefaults\\\\", tail = "\\\\environment]"
        var result: [String: [String: String?]] = [:]
        var current: String?
        for line in text.split(separator: "\n", omittingEmptySubsequences: false) {
            if line.hasPrefix("[") {
                current = nil
                guard let end = line.firstIndex(of: "]") else { continue }
                let section = String(line[...end])
                let lower = section.lowercased()
                guard lower.hasPrefix(head), lower.hasSuffix(tail) else { continue }
                let exe = String(section.dropFirst(head.count).dropLast(tail.count))
                guard !exe.isEmpty, !exe.contains("\\") else { continue }
                current = exe
                result[exe] = result[exe] ?? [:]
                continue
            }
            guard let exe = current, line.hasPrefix("\"") else { continue }
            guard let close = line.range(of: "\"=") else { continue }
            let name = unescape(String(line[line.index(after: line.startIndex)..<close.lowerBound]))
            let raw = line[close.upperBound...]
            if raw.hasPrefix("\""), raw.hasSuffix("\""), raw.count >= 2 {
                result[exe]?[name] = .some(unescape(String(raw.dropFirst().dropLast())))
            } else {
                result[exe]?[name] = .some(nil)
            }
        }
        return result
    }
}
