//
//  LicensesView.swift
//  ManicEmu
//
//  SPDX-License-Identifier: AGPL-3.0-or-later

import UIKit

class LicensesView: BaseView {
    private struct Component {
        let name: String
        let license: String
        let url: URL
    }

    private static let sourceURL = URL(string: "https://github.com/chajinom/OpenJoy")!

    private static let components: [Component] = [
        .init(name: "ManicEMU", license: "AGPL-3.0", url: URL(string: "https://github.com/Lakr233/ManicEmu")!),
        .init(name: "Delta", license: "AGPL-3.0", url: URL(string: "https://github.com/rileytestut/Delta")!),
        .init(name: "Azahar (3DS)", license: "GPL-2.0+", url: URL(string: "https://github.com/azahar-emu/azahar")!),
        .init(name: "melonDS DS (NDS)", license: "GPL-3.0", url: URL(string: "https://github.com/melonDS-emu/melonDS")!),
        .init(name: "DeSmuME (NDS)", license: "GPL-2.0+", url: URL(string: "https://github.com/TASEmulators/desmume")!),
        .init(name: "mGBA (GBA/GB/GBC)", license: "MPL-2.0", url: URL(string: "https://github.com/mgba-emu/mgba")!),
        .init(name: "VBA-M (GBA/GB/GBC)", license: "GPL-2.0+", url: URL(string: "https://github.com/visualboyadvance-m/visualboyadvance-m")!),
        .init(name: "gpSP (GBA)", license: "GPL-2.0+", url: URL(string: "https://github.com/libretro/gpsp")!),
        .init(name: "Gambatte (GB/GBC)", license: "GPL-2.0", url: URL(string: "https://github.com/libretro/gambatte-libretro")!),
        .init(name: "Nestopia (NES)", license: "GPL-2.0", url: URL(string: "https://github.com/libretro/nestopia")!),
        .init(name: "bsnes (SNES)", license: "GPL-3.0", url: URL(string: "https://github.com/bsnes-emu/bsnes")!),
        .init(name: "Mesen-S (SNES)", license: "GPL-3.0", url: URL(string: "https://github.com/SourMesen/Mesen-S")!),
        .init(name: "Snes9x (SNES)", license: "Non-commercial", url: URL(string: "https://github.com/snes9xgit/snes9x")!),
        .init(name: "Beetle PSX / Mednafen (PS1)", license: "GPL-2.0+", url: URL(string: "https://github.com/libretro/beetle-psx-libretro")!),
        .init(name: "PCSX-ReARMed (PS1)", license: "GPL-2.0+", url: URL(string: "https://github.com/libretro/pcsx_rearmed")!),
        .init(name: "Libretro", license: "MIT", url: URL(string: "https://github.com/libretro")!),
    ]

    private lazy var listView: ASListPageView = {
        var navigation = ASListPage.Navigation.defaultNavigation(title: R.string.localizable.openSourceLicenses(),
                                                                 titleIcon: .symbol(.docText))
        navigation.enableClose = showClose

        var sections = [ASListPage.Section]()
        sections.append(.init(cells: [.iconTitleChevronCell(icon: .symbol(.chevronLeftForwardslashChevronRight),
                                                            title: R.string.localizable.sourceCode(),
                                                            chevronTitle: "github.com/chajinom/OpenJoy")],
                              header: .texts([.smallText(R.string.localizable.openSourceLicensesDesc(), numberOfLines: 0)],
                                             pin: false)))
        sections.append(.init(cells: Self.components.map({
            .iconTitleChevronCell(icon: .symbol(.booksVertical),
                                  title: $0.name,
                                  chevronTitle: $0.license)
        })))

        let view = ASListPageView(ASListPage(navigation: navigation,
                                             sections: sections,
                                             backgroundColor: .clear,
                                             listInsets: .insets(bottom: R.Size.ContentInsetBottom),
                                             pageInsets: .insets(top: showClose ? R.Size.SheetGrabberTopInset : R.Size.ContentInsetTop)))
        view.didActionOccurred = { [weak self] listAction in
            guard let self else { return }
            if let (indexPath, _, _) = listAction.normalItemValue {
                let url: URL
                if indexPath.section == 0 {
                    url = Self.sourceURL
                } else {
                    url = Self.components[indexPath.row].url
                }
                UIApplication.shared.open(url)
            } else if let isTapClose = listAction.navigationValue?.isTapClose, isTapClose {
                self.hide()
            }
        }
        return view
    }()

    private let showClose: Bool

    required init?(parameters: Any...) {
        self.showClose = parameters.compactMap({ $0 as? Bool }).first ?? true
        super.init(frame: .zero)

        addSubview(listView)
        listView.snp.makeConstraints { make in
            make.edges.equalToSuperview()
        }
    }

    convenience init(showClose: Bool = true) {
        self.init(parameters: showClose)!
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }
}

extension LicensesView: ShowableView {

}
