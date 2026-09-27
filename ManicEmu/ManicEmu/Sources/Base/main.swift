//
//  main.swift
//  ManicEmu
//
//  Created by Daiuno on 2025/5/13.
//  Copyright © 2025 Manic EMU. All rights reserved.
//
// SPDX-License-Identifier: AGPL-3.0-or-later

#if SIDE_LOAD || DEBUG
_ = jb_enable_ptrace_hack()
#endif

UIApplicationMain(
    CommandLine.argc,
    CommandLine.unsafeArgv,
    NSStringFromClass(ManicApplication.self),
    NSStringFromClass(AppDelegate.self)
)
