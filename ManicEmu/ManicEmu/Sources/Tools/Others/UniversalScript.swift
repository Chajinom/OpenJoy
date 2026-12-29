//
//  UniversalScript.swift
//  ManicJIT-script
//
//  Created by Stossy11 on 20/3/2026.
//
import Foundation

@_silgen_name("OpenJoy3DSBoost_ActivateRuntime")
private func OpenJoy3DSBoost_ActivateRuntime(_ enable: Int32) -> Int32

@_silgen_name("OpenJoy3DSBoost_TranslateCartridge")
private func OpenJoy3DSBoost_TranslateCartridge(
    _ romPath: UnsafePointer<CChar>?,
    _ ojbcPath: UnsafePointer<CChar>?,
    _ outBlocks: UnsafeMutablePointer<UInt32>?,
    _ outFunctions: UnsafeMutablePointer<UInt32>?,
    _ outVfpOps: UnsafeMutablePointer<UInt32>?,
    _ outFromCache: UnsafeMutablePointer<UInt32>?
) -> Int32


private func ojbcDiagLog(_ message: String) {
    NSLog("[OpenJoy3DSBooster] %@", message)
    guard let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first else { return }
    let url = docs.appendingPathComponent("booster_diag.txt")
    let line = "\(Date(timeIntervalSince1970: Date().timeIntervalSince1970)) \(message)\n"
    if let data = line.data(using: .utf8) {
        if FileManager.default.fileExists(atPath: url.path), let h = try? FileHandle(forWritingTo: url) {
            try? h.seekToEnd()
            try? h.write(contentsOf: data)
            try? h.close()
        } else {
            try? data.write(to: url)
        }
    }
}

enum OpenJoy3DSBooster {
    /// Translates/indexes the 3DS ROM into an on-device `.ojbc` bytecode cache
    /// and returns the optimal `citra_cpu_clock_percentage` string for the session.
    static func prepareCartridge(game: Game, jitEnabled: Bool) -> String {
        if jitEnabled {
            _ = OpenJoy3DSBoost_ActivateRuntime(0)
            return "100"
        }

        let ojbcDir = R.Path.ThreeDS.appendingPathComponent("ojbc")
        try? FileManager.default.createDirectory(atPath: ojbcDir, withIntermediateDirectories: true)
        let safeID = game.id.isEmpty ? "default_3ds" : game.id
        let ojbcPath = ojbcDir.appendingPathComponent("\(safeID).ojbc")
        let romPath = game.romUrl.path

        var blocks: UInt32 = 0
        var funcs: UInt32 = 0
        var vfpOps: UInt32 = 0
        var fromCache: UInt32 = 0

        let recommended = romPath.withCString { romCStr in
            ojbcPath.withCString { ojbcCStr in
                OpenJoy3DSBoost_TranslateCartridge(romCStr, ojbcCStr, &blocks, &funcs, &vfpOps, &fromCache)
            }
        }

        let clockPct: Int
        switch UIDevice.performanceTier {
        case .ultra:
            clockPct = recommended > 0 ? min(80, Int(recommended) + 10) : 75
        case .high:
            clockPct = recommended > 0 ? Int(recommended) : 65
        default:
            clockPct = 50
        }

        Log.debug("[OpenJoy3DSBooster] .ojbc \(fromCache == 1 ? "loaded" : "built") for \(game.name): blocks=\(blocks) funcs=\(funcs) vfp=\(vfpOps) clock=\(clockPct)%")
        ojbcDiagLog("ojbc \(fromCache == 1 ? "loaded" : "built") blocks=\(blocks) funcs=\(funcs) vfp=\(vfpOps) clock=\(clockPct)% rec=\(recommended) rom=\(romPath)")
        return "\(clockPct)"
    }

    static func activateRuntimeIfNeeded(jitEnabled: Bool) {
        let hooked = OpenJoy3DSBoost_ActivateRuntime(jitEnabled ? 0 : 1)
        ojbcDiagLog("ActivateRuntime enable=\(jitEnabled ? 0 : 1) hooked=\(hooked)")
        if !jitEnabled {
            Log.debug("[OpenJoy3DSBooster] No-JIT runtime accelerator active (hooked=\(hooked))")
        }
    }
}
