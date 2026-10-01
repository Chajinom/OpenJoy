//
//  SettingsTopView.swift
//  ManicEmu
//
//  Created by Daiuno on 2026/6/25.
//  Copyright © 2026 Manic EMU. All rights reserved.
//

class SettingsTopView: BaseView {
    let adventureCardView = SettingsAdventureCardView()
    
    override init(frame: CGRect) {
        super.init(frame: frame)
        addSubviews([adventureCardView])
        updateViewsConstraints()
    }
    
    @MainActor required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }
    
    func updateViewsConstraints() {
        adventureCardView.snp.remakeConstraints { make in
            make.edges.equalToSuperview()
        }
    }
}
