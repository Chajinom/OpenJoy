//
//  ImportViewController.swift
//  ManicEmu
//
//  Created by Aoshuang Lee on 2024/12/29.
//  Copyright © 2024 Manic EMU. All rights reserved.
//
// SPDX-License-Identifier: AGPL-3.0-or-later

import UIKit

class ImportViewController: BaseViewController {
    private lazy var importServiceListView: ImportServiceListView = {
        let view = ImportServiceListView()
        return view
    }()
    
    override func viewDidLoad() {
        super.viewDidLoad()
        self.setupViews()
    }
    
    private func setupViews() {
        if UIDevice.isPhone {
            view.addSubview(importServiceListView)
            importServiceListView.snp.makeConstraints { make in
                make.top.bottom.equalToSuperview()
                make.leading.trailing.equalTo(view.safeAreaLayoutGuide)
            }
        } else {
            view.backgroundColor = UIColor(.dm, light: .white, dark: .black)
            importServiceListView.backgroundColor = R.Color.BackgroundPrimary
            view.addSubview(importServiceListView)
            importServiceListView.snp.makeConstraints { make in
                make.top.bottom.leading.trailing.equalToSuperview()
            }
        }
    }
    
}

