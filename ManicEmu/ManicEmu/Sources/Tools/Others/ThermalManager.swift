//
//  ThermalManager.swift
//  ManicEmu
//
//  Created by Devin on 2026/9/21.
//  Copyright © 2026 Manic EMU. All rights reserved.
//

import Foundation

/// 监听系统热状态和低电量模式 统一映射为一个性能档位 游戏层据此调整负载
final class ThermalManager {
    static let shared = ThermalManager()
    
    /// - normal: 无限制
    /// - reduced: 设备发热(或低电量模式) 降低负载
    /// - minimal: 设备过热 尽可能降低负载
    enum Profile: Int, Comparable {
        case normal = 0
        case reduced
        case minimal
        
        static func < (lhs: Profile, rhs: Profile) -> Bool {
            lhs.rawValue < rhs.rawValue
        }
    }
    
    /// reduced档位是否由低电量模式触发(而非发热) 用于提示文案
    private(set) var isLowPowerTriggered = false
    
    private(set) var profile: Profile = .normal
    
    /// 档位变化时回调(主线程)
    var onProfileChange: ((Profile) -> Void)?
    
    private var notificationTokens = [Any]()
    private var isStarted = false
    
    private init() {
        recompute(notify: false)
    }
    
    func start() {
        guard !isStarted else { return }
        isStarted = true
        let center = NotificationCenter.default
        notificationTokens.append(center.addObserver(forName: ProcessInfo.thermalStateDidChangeNotification, object: nil, queue: .main) { [weak self] _ in
            self?.recompute(notify: true)
        })
        notificationTokens.append(center.addObserver(forName: .NSProcessInfoPowerStateDidChange, object: nil, queue: .main) { [weak self] _ in
            self?.recompute(notify: true)
        })
    }
    
    private func recompute(notify: Bool) {
        let processInfo = ProcessInfo.processInfo
        let newProfile: Profile
        var lowPowerTriggered = false
        switch processInfo.thermalState {
        case .serious, .critical:
            newProfile = .minimal
        case .fair:
            newProfile = .reduced
        case .nominal:
            if processInfo.isLowPowerModeEnabled {
                newProfile = .reduced
                lowPowerTriggered = true
            } else {
                newProfile = .normal
            }
        @unknown default:
            newProfile = .normal
        }
        guard newProfile != profile else {
            isLowPowerTriggered = lowPowerTriggered
            return
        }
        profile = newProfile
        isLowPowerTriggered = lowPowerTriggered
        if notify {
            onProfileChange?(newProfile)
        }
    }
}
