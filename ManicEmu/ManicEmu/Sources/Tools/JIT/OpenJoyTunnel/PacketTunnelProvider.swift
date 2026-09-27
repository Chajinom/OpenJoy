import NetworkExtension

final class PacketTunnelProvider: NEPacketTunnelProvider {
    override func startTunnel(options: [String: NSObject]?, completionHandler: @escaping (Error?) -> Void) {
        let ipv4 = NEIPv4Settings(addresses: ["10.7.1.1"], subnetMasks: ["255.255.255.255"])
        ipv4.includedRoutes = [NEIPv4Route(destinationAddress: "10.7.0.1", subnetMask: "255.255.255.255")]
        ipv4.excludedRoutes = [.default()]

        let settings = NEPacketTunnelNetworkSettings(tunnelRemoteAddress: "10.7.0.1")
        settings.ipv4Settings = ipv4
        setTunnelNetworkSettings(settings) { [weak self] error in
            guard error == nil else {
                completionHandler(error)
                return
            }
            self?.forwardPackets()
            completionHandler(nil)
        }
    }

    private func forwardPackets() {
        packetFlow.readPackets { [weak self] packets, protocols in
            guard let self else { return }
            var packets = packets
            for index in packets.indices where protocols[index].int32Value == AF_INET && packets[index].count >= 20 {
                packets[index].withUnsafeMutableBytes { bytes in
                    guard let words = bytes.baseAddress?.assumingMemoryBound(to: UInt32.self) else { return }
                    (words[3], words[4]) = (words[4], words[3])
                }
            }
            packetFlow.writePackets(packets, withProtocols: protocols)
            forwardPackets()
        }
    }
}
