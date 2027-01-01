#include "mdaq/DaqEngine.hpp"
#include "mdaq/PacketCodec.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace mdaq {

DaqEngine::DaqEngine(const RuntimeConfig& config)
    : config_(config), registry_(config) {}

DaqEngine::~DaqEngine() { stop(); }

bool DaqEngine::start(bool enableLocalControlServer) {
    if (running_.load()) return true;

    if (config_.persistRegistry) {
        registry_.loadFromDisk();
    }
    usingKernelBypass_    = false;
    passiveSnifferActive_ = false;
    startupWarningMessage_.clear();
    {
        std::lock_guard<std::mutex> lock(learnedLinkMutex_);
        learnedLinkByIp_.clear();
    }

    const uint32_t timeoutMs = std::clamp<uint32_t>(config_.socketTimeoutMs, 10, 5000);

    if (config_.captureMode == CaptureMode::KernelBypass) {
        std::string bypassError;
        if (rawEthernetSocket_.openForUdpPort(config_.udpListenPort, config_.captureInterface, bypassError)) {
            rawEthernetSocket_.setReceiveTimeoutMs(timeoutMs);
            udpSocket_.openUnbound();
            usingKernelBypass_    = true;
            activeTransportLabel_ = "RAW " + rawEthernetSocket_.boundInterfaceSummary() + ":" +
                                    std::to_string(config_.udpListenPort) + " (L2 bypass)";
        } else {
#ifdef _WIN32
            startupWarningMessage_ =
                "L2 raw capture unavailable (" + bypassError +
                ") - fell back to UDP socket. Install Npcap (https://npcap.com) for L2 MAC capture/TX without ARP.";
#else
            startupWarningMessage_ =
                "L2 raw capture unavailable (" + bypassError +
                ") - fell back to UDP socket. Grant CAP_NET_RAW with: sudo setcap cap_net_raw+ep <binary>";
#endif
        }
    }

    if (!usingKernelBypass_) {
        std::string bindErr;
        const int recvBufBytes = static_cast<int>(std::clamp<uint32_t>(config_.udpRecvBufferKb, 64, 65536)) * 1024;
        if (!udpSocket_.bindToPort(config_.udpListenPort, config_.udpBindAddress, config_.udpReuseAddress, recvBufBytes, &bindErr)) {
            activeTransportLabel_  = "UDP " + config_.udpBindAddress + ":" + std::to_string(config_.udpListenPort) + " (bind failed)";
            startupWarningMessage_ = "Failed to bind " + config_.udpBindAddress + ":" + std::to_string(config_.udpListenPort) + " — " + bindErr;
            return false;
        }
        udpSocket_.setReceiveTimeoutMs(timeoutMs);
        activeTransportLabel_ = "UDP " + config_.udpBindAddress + ":" + std::to_string(config_.udpListenPort);

        // Even in udp_socket mode, passively sniff Ethernet headers if Npcap / AF_PACKET is available
        if (config_.captureMode == CaptureMode::KernelUdpSocket) {
            std::string snifferErr;
            if (passiveMacSniffer_.openForUdpPort(config_.udpListenPort, config_.captureInterface, snifferErr)) {
                passiveMacSniffer_.setReceiveTimeoutMs(timeoutMs);
                passiveSnifferActive_ = true;
                activeTransportLabel_ += " + L2 MAC";
            }
        }
    }

    bool controlServerBound = false;
    if (enableLocalControlServer && config_.enableControlServer) {
        std::string ctrlErr;
        controlServerBound = controlSocket_.bindToPort(config_.controlPort, "127.0.0.1", false, 64 * 1024, &ctrlErr);
        if (controlServerBound) {
            controlSocket_.setReceiveTimeoutMs(200);
        } else if (startupWarningMessage_.empty()) {
            startupWarningMessage_ = "Local control port " + std::to_string(config_.controlPort) + " unavailable: " + ctrlErr;
        }
    }

    running_.store(true);
    ethernetThread_    = std::thread(&DaqEngine::ethernetReceiveLoop, this);
    maintenanceThread_ = std::thread(&DaqEngine::maintenanceLoop, this);
    if (passiveSnifferActive_) passiveSnifferThread_ = std::thread(&DaqEngine::passiveMacSnifferLoop, this);
    if (controlServerBound)    controlThread_        = std::thread(&DaqEngine::localControlLoop, this);
    return true;
}

bool DaqEngine::reconfigure(const RuntimeConfig& newConfig, bool enableLocalControlServer) {
    stop();
    config_ = newConfig;
    registry_.updateConfig(newConfig);
    return start(enableLocalControlServer);
}

void DaqEngine::stop() {
    if (!running_.exchange(false)) return;
    if (ethernetThread_.joinable())       ethernetThread_.join();
    if (passiveSnifferThread_.joinable()) passiveSnifferThread_.join();
    if (maintenanceThread_.joinable())    maintenanceThread_.join();
    if (controlThread_.joinable())        controlThread_.join();
    rawEthernetSocket_.closeSocket();
    passiveMacSniffer_.closeSocket();
    udpSocket_.closeSocket();
    controlSocket_.closeSocket();
    passiveSnifferActive_ = false;
    if (config_.persistRegistry) {
        registry_.saveToDisk();
    }
}

bool DaqEngine::isRunning() const { return running_.load(); }

uint16_t DaqEngine::nextTransmitSequenceForSlot(uint32_t slotId) {
    std::lock_guard<std::mutex> lock(transmitSequenceMutex_);
    uint16_t& nextSequence = transmitSequenceBySlot_[slotId];
    return nextSequence++;
}

uint16_t DaqEngine::resolveCommandPort(const DaqSummary& record) const {
    if (config_.daqCommandPort == 0) return record.sourcePort;
    if (record.ipAddress.rfind("127.", 0) == 0 && config_.daqCommandPort == config_.udpListenPort) {
        return record.sourcePort;
    }
    return config_.daqCommandPort;
}

bool DaqEngine::transmitCommandToDaq(
    const DaqSummary&           record,
    uint16_t                    targetPort,
    const std::vector<uint8_t>& packetBytes
) {
    const bool isLoopbackTarget = (record.ipAddress.rfind("127.", 0) == 0);
    if (!isLoopbackTarget && record.receiveInterfaceIndex > 0 && record.macPacked != 0) {
        if (usingKernelBypass_) {
            if (rawEthernetSocket_.sendUdpFrame(
                    record.receiveInterfaceIndex,
                    record.macAddress,
                    record.ipAddress,
                    config_.udpListenPort,
                    targetPort,
                    packetBytes.data(),
                    packetBytes.size()
                )) {
                return true;
            }
        } else if (passiveSnifferActive_) {
            if (passiveMacSniffer_.sendUdpFrame(
                    record.receiveInterfaceIndex,
                    record.macAddress,
                    record.ipAddress,
                    config_.udpListenPort,
                    targetPort,
                    packetBytes.data(),
                    packetBytes.size()
                )) {
                return true;
            }
        }
    }
    return udpSocket_.sendDatagram(record.ipAddress, targetPort, packetBytes.data(), packetBytes.size());
}

void DaqEngine::passiveMacSnifferLoop() {
    std::vector<RawUdpFrame> frameBatch(RawEthernetSocket::kMaxBatchSize);
    while (running_.load()) {
        const size_t count = passiveMacSniffer_.receiveUdpPayloadBatch(frameBatch.data(), frameBatch.size());
        if (count == 0) continue;

        for (size_t i = 0; i < count; ++i) {
            const RawUdpFrame& f = frameBatch[i];
            if (f.senderIpv4NetworkOrder == 0 || f.senderMacPacked == 0) continue;
            bool changed = false;
            {
                std::lock_guard<std::mutex> lock(learnedLinkMutex_);
                auto& entry = learnedLinkByIp_[f.senderIpv4NetworkOrder];
                if (entry.first != f.senderMacPacked || entry.second != f.interfaceIndex) {
                    entry   = { f.senderMacPacked, f.interfaceIndex };
                    changed = true;
                }
            }
            if (changed) {
                registry_.updateLearnedLinkInfo(f.senderIpv4NetworkOrder, f.senderMacPacked, f.interfaceIndex);
            }
        }
    }
}

void DaqEngine::ethernetReceiveLoop() {
    std::vector<RawUdpFrame> frameBatch(RawEthernetSocket::kMaxBatchSize);
    std::vector<uint32_t>    touchedSlots;
    touchedSlots.reserve(8);

    std::unordered_map<uint32_t, std::pair<uint64_t, int64_t>> arpMacCache;
    std::unordered_map<uint32_t, int64_t>                      lastAutoProbeMsBySlot;
    const uint32_t probeSec = config_.autoProbeIntervalSec > 0 ? config_.autoProbeIntervalSec : config_.daqTimeoutSeconds;
    const int64_t  autoProbeIntervalMs = static_cast<int64_t>(probeSec) * 1000;

    while (running_.load()) {
        size_t batchCount = 0;
        if (usingKernelBypass_) {
            batchCount = rawEthernetSocket_.receiveUdpPayloadBatch(frameBatch.data(), frameBatch.size());
        } else {
            ReceivedDatagram metadata;
            if (udpSocket_.receiveDatagram(frameBatch[0].payload.data(), frameBatch[0].payload.size(), metadata)) {
                const int64_t  nowMs  = currentEpochMilliseconds();
                const uint32_t ipv4   = parseIpv4ToNetworkOrder(metadata.senderIp);
                uint64_t macPacked    = 0;
                uint32_t ifIndex      = 0;

                if (passiveSnifferActive_) {
                    std::lock_guard<std::mutex> lock(learnedLinkMutex_);
                    if (const auto it = learnedLinkByIp_.find(ipv4); it != learnedLinkByIp_.end()) {
                        macPacked = it->second.first;
                        ifIndex   = it->second.second;
                    }
                }

                if (macPacked == 0) {
                    const auto cached = arpMacCache.find(ipv4);
                    if (cached != arpMacCache.end() && (nowMs - cached->second.second) < 30000) {
                        macPacked = cached->second.first;
                    } else {
                        macPacked = parseMacToPacked(resolveMacAddressFromArpCache(metadata.senderIp));
                        arpMacCache[ipv4] = { macPacked, nowMs };
                    }
                }

                frameBatch[0].senderIpv4NetworkOrder = ipv4;
                frameBatch[0].senderMacPacked        = macPacked;
                frameBatch[0].senderPort             = metadata.senderPort;
                frameBatch[0].interfaceIndex         = ifIndex;
                frameBatch[0].payloadLength          = static_cast<uint16_t>(metadata.byteCount);
                batchCount = 1;
            }
        }

        if (batchCount == 0) continue;

        registry_.ingestRawBatch(
            frameBatch.data(), batchCount, &captureRing_, config_.udpListenPort, touchedSlots
        );

        if (!config_.autoProbeEnabled) continue;
        const int64_t nowMs = currentEpochMilliseconds();
        for (uint32_t slotId : touchedSlots) {
            const auto lastProbeEntry = lastAutoProbeMsBySlot.find(slotId);
            if (lastProbeEntry == lastAutoProbeMsBySlot.end() ||
                (nowMs - lastProbeEntry->second) > autoProbeIntervalMs) {
                lastAutoProbeMsBySlot[slotId] = nowMs;
                std::string probeSummary;
                sendFullStatusCheck(slotId, probeSummary);
            }
        }
    }
}

void DaqEngine::maintenanceLoop() {
    uint32_t elapsedSeconds = 0;
    while (running_.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        if (!running_.load()) break;
        registry_.evictTimedOutDaqs();
        registry_.updateRollingRates(1.0);
        if (config_.persistRegistry && ++elapsedSeconds % 5 == 0) registry_.syncToDiskIfDirty();
    }
}

void DaqEngine::localControlLoop() {
    std::array<uint8_t, 1024> requestBuffer{};
    ReceivedDatagram sender;

    while (running_.load()) {
        if (!controlSocket_.receiveDatagram(requestBuffer.data(), requestBuffer.size(), sender)) continue;
        const std::string commandLine(reinterpret_cast<const char*>(requestBuffer.data()), sender.byteCount);
        const std::string response = executeControlCommand(commandLine);
        controlSocket_.sendDatagram(
            sender.senderIp, sender.senderPort,
            reinterpret_cast<const uint8_t*>(response.data()), response.size()
        );
    }
}

bool DaqEngine::sendChannelCheckRequest(uint32_t daqSlotId, uint8_t channelNumber, std::string& statusSummary) {
    const auto maybeRecord = registry_.findBySlotId(daqSlotId);
    if (!maybeRecord.has_value()) {
        statusSummary = "DAQ " + std::to_string(daqSlotId) + " is not in registry";
        return false;
    }

    const uint16_t targetPort     = resolveCommandPort(*maybeRecord);
    const uint16_t sequenceNumber = nextTransmitSequenceForSlot(daqSlotId);
    const auto checkPacket        = PacketCodec::encodeChannelCheckRequest(sequenceNumber, channelNumber);

    const bool sent = transmitCommandToDaq(*maybeRecord, targetPort, checkPacket);
    if (sent) {
        captureRing_.recordTransmittedPacket(
            currentEpochMilliseconds(), daqSlotId, maybeRecord->ipAddress, targetPort,
            config_.udpListenPort, sequenceNumber, checkPacket.data(), checkPacket.size()
        );
    }

    std::string knownStatus = "UNKNOWN";
    uint64_t latestCount    = 0;
    if (channelNumber < DaqSummary::kMaxChannels && maybeRecord->channels[channelNumber].seen) {
        knownStatus = channelStatusToString(maybeRecord->channels[channelNumber].status);
        latestCount = maybeRecord->channels[channelNumber].latestCounterValue;
    }

    const char* halfLabel = (channelNumber >= PacketCodec::kChannelsPerStatusHalf) ? "BOT(40-79)" : "TOP(0-39)";
    std::ostringstream summary;
    summary << "Sent CHECK_" << halfLabel << "+FLUSH (seq=" << sequenceNumber << ") to DAQ " << daqSlotId
            << " (" << maybeRecord->ipAddress << ":" << targetPort << ")"
            << " ch " << static_cast<int>(channelNumber)
            << " | status: " << knownStatus
            << " | count: " << latestCount;
    statusSummary = summary.str();
    return sent;
}

bool DaqEngine::sendFullStatusCheck(uint32_t daqSlotId, std::string& statusSummary) {
    const auto maybeRecord = registry_.findBySlotId(daqSlotId);
    if (!maybeRecord.has_value()) {
        statusSummary = "DAQ " + std::to_string(daqSlotId) + " is not in registry";
        return false;
    }

    const uint16_t targetPort     = resolveCommandPort(*maybeRecord);
    const uint16_t sequenceNumber = nextTransmitSequenceForSlot(daqSlotId);
    const auto packetBytes        = PacketCodec::encodeFullStatusCheckRequest(sequenceNumber);
    const bool sent               = transmitCommandToDaq(*maybeRecord, targetPort, packetBytes);

    if (sent) {
        captureRing_.recordTransmittedPacket(
            currentEpochMilliseconds(), daqSlotId, maybeRecord->ipAddress, targetPort,
            config_.udpListenPort, sequenceNumber, packetBytes.data(), packetBytes.size()
        );
    }

    std::ostringstream summary;
    summary << "Sent CHECK_TOP+BOT+FLUSH (seq=" << sequenceNumber << ") to DAQ " << daqSlotId
            << " (" << maybeRecord->ipAddress << ":" << targetPort << ")";
    statusSummary = summary.str();
    return sent;
}

bool DaqEngine::sendFlushRequest(uint32_t daqSlotId, std::string& statusSummary) {
    const auto maybeRecord = registry_.findBySlotId(daqSlotId);
    if (!maybeRecord.has_value()) {
        statusSummary = "DAQ " + std::to_string(daqSlotId) + " is not in registry";
        return false;
    }

    const uint16_t targetPort     = resolveCommandPort(*maybeRecord);
    const uint16_t sequenceNumber = nextTransmitSequenceForSlot(daqSlotId);
    const auto packetBytes        = PacketCodec::encodeFlushRequest(sequenceNumber);
    const bool sent               = transmitCommandToDaq(*maybeRecord, targetPort, packetBytes);

    if (sent) {
        captureRing_.recordTransmittedPacket(
            currentEpochMilliseconds(), daqSlotId, maybeRecord->ipAddress, targetPort,
            config_.udpListenPort, sequenceNumber, packetBytes.data(), packetBytes.size()
        );
    }

    std::ostringstream summary;
    summary << "Sent FLUSH (seq=" << sequenceNumber << ") to DAQ " << daqSlotId
            << " (" << maybeRecord->ipAddress << ":" << targetPort << ")";
    statusSummary = summary.str();
    return sent;
}

std::string DaqEngine::executeControlCommand(const std::string& rawCommandLine) {
    std::istringstream tokens(rawCommandLine);
    std::string verb;
    tokens >> verb;

    if (verb == "PING") return "PONG";
    if (verb == "IP") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: ip <daq_id>";
        const auto record = registry_.findBySlotId(slotId);
        return record ? record->ipAddress : ("DAQ " + std::to_string(slotId) + " not found");
    }
    if (verb == "MAC") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: mac <daq_id>";
        const auto record = registry_.findBySlotId(slotId);
        return record ? record->macAddress : ("DAQ " + std::to_string(slotId) + " not found");
    }
    if (verb == "CHECK") {
        uint32_t slotId = 0;
        std::string target;
        if (!(tokens >> slotId >> target)) return "Usage: check <daq_id> <channel|all>";
        std::string summary;
        if (target == "all" || target == "ALL") {
            sendFullStatusCheck(slotId, summary);
        } else {
            try {
                const uint32_t channelNumber = static_cast<uint32_t>(std::stoul(target));
                sendChannelCheckRequest(slotId, static_cast<uint8_t>(channelNumber), summary);
            } catch (...) {
                return "Usage: check <daq_id> <channel|all>";
            }
        }
        return summary;
    }
    if (verb == "FLUSH") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: flush <daq_id>";
        std::string summary;
        sendFlushRequest(slotId, summary);
        return summary;
    }
    if (verb == "LIST") {
        const auto daqs = registry_.snapshotAllSummaries();
        if (daqs.empty()) return "No active DAQs registered.";
        std::ostringstream output;
        output << std::left << std::setw(8) << "ALIAS" << std::setw(18) << "IP"
               << std::setw(20) << "MAC" << std::setw(10) << "CHANNELS"
               << std::setw(12) << "GRAINS/S" << std::setw(10) << "SEQ_ERR"
               << std::setw(10) << "CSUM_ERR" << "PACKETS\n";
        for (const auto& daq : daqs) {
            output << std::left << std::setw(8) << daq.alias() << std::setw(18) << daq.ipAddress
                   << std::setw(20) << daq.macAddress << std::setw(10) << daq.activeChannelCount()
                   << std::setw(12) << std::fixed << std::setprecision(1) << daq.grainsPerSecond
                   << std::setw(10) << daq.sequenceErrorCount
                   << std::setw(10) << daq.checksumErrorCount
                   << daq.totalPacketsReceived << "\n";
        }
        return output.str();
    }
    if (verb == "STATUS") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: status <daq_id>";
        const auto record = registry_.findBySlotId(slotId);
        if (!record) return "DAQ " + std::to_string(slotId) + " not found";
        std::ostringstream output;
        output << record->alias() << " [" << record->ipAddress << " | " << record->macAddress
               << " | seqErr=" << record->sequenceErrorCount << " csumErr=" << record->checksumErrorCount << "]\n";
        if (record->activeChannelCount() == 0) {
            output << "  No channels reported yet.\n";
        } else {
            for (const auto& channel : record->channels) {
                if (!channel.seen) continue;
                output << "  ch " << std::setw(2) << static_cast<int>(channel.channelNumber)
                       << " : " << std::left << std::setw(8) << channelStatusToString(channel.status)
                       << " count=" << channel.latestCounterValue
                       << " eff=" << std::fixed << std::setprecision(1) << channel.latestEfficiency << "%"
                       << " metric=" << channel.latestMetricValue << "\n";
            }
        }
        return output.str();
    }
    if (verb == "STATS") {
        const auto stats = registry_.computeAggregateStats();
        std::ostringstream output;
        output << "Transport   : " << activeTransportLabel_ << "\n"
               << "Active DAQs : " << stats.activeDaqCount << "/" << stats.maxRegistrySlots << "\n"
               << "Packets     : " << stats.totalPackets << " (seqErr=" << stats.totalSequenceErrors
               << " csumErr=" << stats.totalChecksumErrors << ")\n"
               << "Grains      : " << stats.totalGrains << " ("
               << std::fixed << std::setprecision(1) << stats.aggregateGrainsPerSec << " grains/s)\n"
               << "Channels    : OPTIMAL=" << stats.healthyChannelCount
               << " UNKNOWN=" << stats.unknownChannelCount
               << " DOWN=" << stats.downChannelCount;
        return output.str();
    }
    return "Unknown command: " + verb;
}

bool DaqEngine::sendLocalControlQuery(
    uint16_t           controlPort,
    const std::string& commandLine,
    std::string&       outResponse,
    uint32_t           timeoutMs
) {
    SocketSubsystemGuard guard;
    UdpSocket clientSocket;
    if (!clientSocket.openUnbound()) return false;
    clientSocket.setReceiveTimeoutMs(timeoutMs);

    if (!clientSocket.sendDatagram(
            "127.0.0.1", controlPort,
            reinterpret_cast<const uint8_t*>(commandLine.data()),
            commandLine.size()
        )) {
        return false;
    }

    std::array<uint8_t, 4096> replyBuffer{};
    ReceivedDatagram replyMetadata;
    if (!clientSocket.receiveDatagram(replyBuffer.data(), replyBuffer.size(), replyMetadata)) return false;

    outResponse.assign(reinterpret_cast<const char*>(replyBuffer.data()), replyMetadata.byteCount);
    return true;
}

}
