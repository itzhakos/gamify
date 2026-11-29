import Foundation

/// Steam Input forced on for the games whose fix asks for it (`GameFix.steamInput`): the
/// per-game choice in Steam's Properties > Controller is `"UseSteamControllerConfig" "2"` under
/// `UserLocalConfigStore/apps/<appid>` in every account's userdata/<id>/config/localconfig.vdf.
/// Steam keeps that file in memory and writes it back when it quits, so it is edited only while
/// Steam is not running (`Runtime.steam(in:)`, before it starts Steam). A game that already has
/// a value keeps it: the user may have chosen otherwise in Steam.
extension Steam {
    static let steamInputKey = "UseSteamControllerConfig"

    /// The Steam app ids whose fix forces Steam Input on.
    public static var steamInputAppIDs: [Int] {
        GameFixes.all.filter(\.steamInput).compactMap(\.steamAppID)
    }

    /// userdata/<account>/config/localconfig.vdf of every account that signed in to this Steam.
    public static func localConfigFiles(in bottle: Bottle) -> [URL] {
        let userdata = bottle.steamDir.appendingPathComponent("userdata")
        let ids = (try? FileManager.default.contentsOfDirectory(atPath: userdata.path)) ?? []
        return ids.sorted().compactMap { id in
            let file = userdata.appendingPathComponent(id).appendingPathComponent("config/localconfig.vdf")
            return FileManager.default.fileExists(atPath: file.path) ? file : nil
        }
    }

    /// Writes Steam Input on for `steamInputAppIDs` into every account's localconfig.vdf that
    /// lacks a value for them. Call only while Steam is not running. Returns the files changed.
    @discardableResult
    public static func applySteamInputFixes(in bottle: Bottle) -> [URL] {
        let ids = steamInputAppIDs
        guard !ids.isEmpty else { return [] }
        return localConfigFiles(in: bottle).filter { file in
            guard let data = try? Data(contentsOf: file),
                  let text = String(data: data, encoding: .utf8),
                  let changed = forcingSteamInput(ids, in: text) else { return false }
            return (try? Data(changed.utf8).write(to: file, options: .atomic)) != nil
        }
    }

    /// `text` (a localconfig.vdf) with `"UseSteamControllerConfig" "2"` added for every app id
    /// that has no such value yet, or nil when nothing changes or the text has no
    /// UserLocalConfigStore block. Only inserts lines; everything else stays byte for byte.
    public static func forcingSteamInput(_ appIDs: [Int], in text: String) -> String? {
        var bytes = Array(text.utf8)
        var changed = false
        for id in appIDs {
            guard let store = VDFNode.parse(bytes).first(where: { $0.key.caseInsensitiveCompare("UserLocalConfigStore") == .orderedSame }),
                  let storeClose = store.close else { return changed ? String(decoding: bytes, as: UTF8.self) : nil }
            let line = "\"\(steamInputKey)\"\t\t\"2\"\n"
            var insert: (at: Int, text: String)?
            if let apps = store.child("apps") {
                guard let appsClose = apps.close else { continue }   // "apps" with a value, not a block
                if let app = apps.child(String(id)) {
                    guard let open = app.open, app.child(steamInputKey) == nil else { continue }
                    let at = open + 1 < bytes.count && bytes[open + 1] == UInt8(ascii: "\n") ? open + 2 : open + 1
                    insert = (at, "\t\t\t" + line)
                } else {
                    insert = (lineStart(appsClose, bytes), "\t\t\"\(id)\"\n\t\t{\n\t\t\t\(line)\t\t}\n")
                }
            } else {
                insert = (lineStart(storeClose, bytes), "\t\"apps\"\n\t{\n\t\t\"\(id)\"\n\t\t{\n\t\t\t\(line)\t\t}\n\t}\n")
            }
            if let insert {
                bytes.insert(contentsOf: Array(insert.text.utf8), at: insert.at)
                changed = true
            }
        }
        return changed ? String(decoding: bytes, as: UTF8.self) : nil
    }

    /// Where the line holding `index` starts, when only tabs and spaces precede it on that line;
    /// else `index` itself (still valid KeyValues, just not on a line of its own; files Steam
    /// wrote close every block on a line of its own).
    private static func lineStart(_ index: Int, _ bytes: [UInt8]) -> Int {
        var i = index
        while i > 0, bytes[i - 1] == UInt8(ascii: "\t") || bytes[i - 1] == UInt8(ascii: " ") { i -= 1 }
        return i == 0 || bytes[i - 1] == UInt8(ascii: "\n") ? i : index
    }

    /// A KeyValues entry with the byte offsets of its braces, for inserting lines in place.
    struct VDFNode {
        var key: String
        /// Offset of "{" and "}" for a block; nil for a `"key" "value"` pair.
        var open: Int?
        var close: Int?
        var children: [VDFNode] = []

        func child(_ key: String) -> VDFNode? {
            children.first { $0.key.caseInsensitiveCompare(key) == .orderedSame }
        }

        /// Top-level entries. Strings keep their escapes as written (keys never have any).
        static func parse(_ bytes: [UInt8]) -> [VDFNode] {
            enum Token { case string(String), open(Int), close(Int) }
            var tokens: [Token] = []
            var i = 0
            while i < bytes.count {
                switch bytes[i] {
                case UInt8(ascii: "\""):
                    var j = i + 1
                    while j < bytes.count, bytes[j] != UInt8(ascii: "\"") {
                        j += bytes[j] == UInt8(ascii: "\\") ? 2 : 1
                    }
                    tokens.append(.string(String(decoding: bytes[(i + 1)..<min(j, bytes.count)], as: UTF8.self)))
                    i = j + 1
                case UInt8(ascii: "{"): tokens.append(.open(i)); i += 1
                case UInt8(ascii: "}"): tokens.append(.close(i)); i += 1
                case UInt8(ascii: "/") where i + 1 < bytes.count && bytes[i + 1] == UInt8(ascii: "/"):
                    while i < bytes.count, bytes[i] != UInt8(ascii: "\n") { i += 1 }
                default: i += 1
                }
            }
            var t = 0
            // Entries up to the matching "}" (returned with its offset) or the end.
            func block() -> ([VDFNode], Int?) {
                var nodes: [VDFNode] = []
                while t < tokens.count {
                    guard case .string(let key) = tokens[t] else {
                        if case .close(let at) = tokens[t] { t += 1; return (nodes, at) }
                        t += 1; continue   // stray "{": skip
                    }
                    t += 1
                    guard t < tokens.count else { break }
                    switch tokens[t] {
                    case .string:
                        nodes.append(VDFNode(key: key)); t += 1
                    case .open(let at):
                        t += 1
                        let (children, close) = block()
                        nodes.append(VDFNode(key: key, open: at, close: close, children: children))
                    case .close(let at):
                        t += 1; return (nodes, at)
                    }
                }
                return (nodes, nil)
            }
            return block().0
        }
    }
}
