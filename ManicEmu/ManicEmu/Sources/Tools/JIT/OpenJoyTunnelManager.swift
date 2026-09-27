#if SIDE_LOAD
import Foundation
import NetworkExtension

final class OpenJoyTunnelManager {
    static let shared = OpenJoyTunnelManager()

    private let providerBundleIdentifier = "com.chajinom.openjoy.OpenJoyTunnel"
    private let connectionTimeout: TimeInterval = 10
    private var isStarting = false
    private var connectedThisProcess = false
    private var completions: [(Result<Void, Error>) -> Void] = []

    private init() {}

    func ensureConnected(completion: @escaping (Result<Void, Error>) -> Void) {
        dispatchPrecondition(condition: .onQueue(.main))
        completions.append(completion)
        guard !isStarting else { return }
        isStarting = true

        NETunnelProviderManager.loadAllFromPreferences { [weak self] managers, error in
            DispatchQueue.main.async {
                guard let self else { return }
                if let error {
                    self.finish(.failure(error))
                    return
                }
                if let manager = managers?.first(where: { ($0.protocolConfiguration as? NETunnelProviderProtocol)?.providerBundleIdentifier == self.providerBundleIdentifier }) {
                    self.start(manager)
                } else {
                    self.createAndStart()
                }
            }
        }
    }

    private func createAndStart() {
        let manager = NETunnelProviderManager()
        let configuration = NETunnelProviderProtocol()
        configuration.providerBundleIdentifier = providerBundleIdentifier
        configuration.serverAddress = "OpenJoy Local JIT"
        manager.protocolConfiguration = configuration
        manager.localizedDescription = "OpenJoy Local JIT"
        manager.isEnabled = true
        manager.saveToPreferences { [weak self] error in
            DispatchQueue.main.async {
                guard let self else { return }
                if let error {
                    self.finish(.failure(error))
                    return
                }
                manager.loadFromPreferences { error in
                    DispatchQueue.main.async {
                        if let error {
                            self.finish(.failure(error))
                        } else {
                            self.start(manager)
                        }
                    }
                }
            }
        }
    }

    private func start(_ manager: NETunnelProviderManager) {
        switch manager.connection.status {
        case .connected where connectedThisProcess:
            finish(.success(()))
        case .connected:
            manager.connection.stopVPNTunnel()
            waitForDisconnection(manager)
        case .connecting, .reasserting:
            waitForConnection(manager)
        default:
            startTunnel(manager)
        }
    }

    private func startTunnel(_ manager: NETunnelProviderManager) {
        do {
            try manager.connection.startVPNTunnel()
            waitForConnection(manager)
        } catch {
            finish(.failure(error))
        }
    }

    private func waitForDisconnection(_ manager: NETunnelProviderManager) {
        let deadline = Date().addingTimeInterval(connectionTimeout)
        func poll() {
            if manager.connection.status == .disconnected || manager.connection.status == .invalid {
                startTunnel(manager)
            } else if Date() >= deadline {
                finish(.failure(NSError(domain: "OpenJoyTunnel", code: 3, userInfo: [NSLocalizedDescriptionKey: "No se pudo reiniciar el túnel JIT local."])))
            } else {
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.2, execute: poll)
            }
        }
        poll()
    }

    private func waitForConnection(_ manager: NETunnelProviderManager) {
        let deadline = Date().addingTimeInterval(connectionTimeout)
        func poll() {
            switch manager.connection.status {
            case .connected:
                connectedThisProcess = true
                finish(.success(()))
            case .invalid, .disconnected where Date() >= deadline:
                finish(.failure(NSError(domain: "OpenJoyTunnel", code: 1, userInfo: [NSLocalizedDescriptionKey: "No se pudo activar el túnel JIT local."])))
            default:
                if Date() >= deadline {
                    finish(.failure(NSError(domain: "OpenJoyTunnel", code: 2, userInfo: [NSLocalizedDescriptionKey: "El túnel JIT local agotó el tiempo de espera."])))
                } else {
                    DispatchQueue.main.asyncAfter(deadline: .now() + 0.2, execute: poll)
                }
            }
        }
        poll()
    }

    private func finish(_ result: Result<Void, Error>) {
        let callbacks = completions
        completions.removeAll()
        isStarting = false
        callbacks.forEach { $0(result) }
    }
}
#endif
