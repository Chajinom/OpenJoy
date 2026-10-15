//
//  UniversalScript.swift
//  ManicJIT-script
//
//  Created by Stossy11 on 20/3/2026.
//
import Foundation

#if SIDE_LOAD
/// `uname` machine id, e.g. `iPad13,16`.
private func hardwareIdentifier() -> String {
    var systemInfo = utsname()
    uname(&systemInfo)
    return withUnsafePointer(to: &systemInfo.machine) {
        $0.withMemoryRebound(to: CChar.self, capacity: 1) {
            String(cString: $0)
        }
    }
}

/// iOS 26+ only. TXM is A15+/M2+ (`iPhone`/`iPad` machine major >= 14).
/// Unparseable IDs stay PPL so we never brk on unknown hardware.
private func hasTXMSilicon() -> Bool {
    let id = hardwareIdentifier()
    let digits: Substring
    if id.hasPrefix("iPhone") {
        digits = id.dropFirst(6)
    } else if id.hasPrefix("iPad") {
        digits = id.dropFirst(4)
    } else {
        return false
    }
    guard let comma = digits.firstIndex(of: ","),
          let major = Int(digits[..<comma]) else {
        return false
    }
    return major >= 13
}

enum JITMemoryPath {
    case legacy
    case ppl
    case txm
}

public extension ProcessInfo {
    /// A15+ / M2+ silicon. Independent of OS version.
    var hasTXMSilicon: Bool { ManicEmu.hasTXMSilicon() }

    /// Allocator path cores use: iOS < 26 is always legacy W^X.
    internal var jitMemoryPath: JITMemoryPath {
        if operatingSystemVersion.majorVersion < 26 {
            return .legacy
        }
        return ManicEmu.hasTXMSilicon() ? .txm : .ppl
    }

    var hasTXM: Bool {
        let v = operatingSystemVersion
        if v.majorVersion < 26 {
            Log.debug("[JIT Env] Device: Legacy machine=\(hardwareIdentifier())")
            return false
        }
        let result = ManicEmu.hasTXMSilicon()
        Log.debug("[JIT Env] Device: \(result ? "TXM" : "PPL") machine=\(hardwareIdentifier())")
        return result
    }
}


@_silgen_name("BreakSendJITScript")
func BreakSendJITScript(_ script: UnsafePointer<CChar>!, _ length: size_t)

@_silgen_name("JIT26Detach")
func JIT26Detach()

func handler(sig: Int32, info: UnsafeMutablePointer<siginfo_t>?, context: UnsafeMutableRawPointer?) {
    guard let context = context else { return }
    let uc = context.bindMemory(to: ucontext_t.self, capacity: 1)
    uc.pointee.uc_mcontext.pointee.__ss.__pc += 4
    uc.pointee.uc_mcontext.pointee.__ss.__x.0 = 0
}

// here to stop app from crashing when app launched without JIT attached on 26 TXM
func JIT26BreakpointHandler() {
    var sa = sigaction()
    sa.sa_flags = SA_SIGINFO
    
    sa.__sigaction_u.__sa_sigaction = handler
    
    sigaction(SIGTRAP, &sa, nil)
}
#endif

func setupUniversalScript(gameType: GameType) {
#if SIDE_LOAD
    guard #available(iOS 19.0, *) else { return }
    guard ProcessInfo.processInfo.hasTXM else { return }
    
    JIT26BreakpointHandler()
    
    var script: String? = nil
    switch gameType {
    case ._3ds:
        script = """
          legacyCommands[0x70] = function(b) {};
          legacyCommands[0x71] = function(b) {};
      """
    case .n64:
        // TXM uses core-side brk #0xf00d (universal.js). Stub leftover 0x69
        // so an old dynarec binary cannot call prepare_memory_region after detach.
        script = """
          legacyCommands[0x70] = function(b) {};
          legacyCommands[0x71] = function(b) {};
          legacyCommands[0x69] = function(b) {};
      """
    default: return
    }
    
    guard let script else { return }
    
    BreakSendJITScript(script, script.count)
#endif
}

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
        return "\(clockPct)"
    }

    static func activateRuntimeIfNeeded(jitEnabled: Bool) {
        let hooked = OpenJoy3DSBoost_ActivateRuntime(jitEnabled ? 0 : 1)
        if !jitEnabled {
            Log.debug("[OpenJoy3DSBooster] No-JIT runtime accelerator active (hooked=\(hooked))")
        }
    }
}

