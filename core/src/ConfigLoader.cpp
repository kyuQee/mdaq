#include "mdaq/ConfigLoader.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace mdaq {

namespace {

std::string trimWhitespace(const std::string& rawText) {
    const auto firstContentIndex = rawText.find_first_not_of(" \t\r\n");
    if (firstContentIndex == std::string::npos) return "";
    const auto lastContentIndex = rawText.find_last_not_of(" \t\r\n");
    return rawText.substr(firstContentIndex, lastContentIndex - firstContentIndex + 1);
}

bool parseBool(const std::string& value, bool fallback) {
    std::string lower = value;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (lower == "true" || lower == "1" || lower == "yes" || lower == "on")  return true;
    if (lower == "false" || lower == "0" || lower == "no" || lower == "off") return false;
    return fallback;
}

std::filesystem::path userAppDataDir() {
    namespace fs = std::filesystem;
#ifdef _WIN32
    if (const char* localAppData = std::getenv("LOCALAPPDATA"); localAppData && *localAppData) {
        return fs::path(localAppData) / "mdaq";
    }
#endif
    return {};
}

void resolveWritableRegistryPath(RuntimeConfig& config) {
#ifdef _WIN32
    namespace fs = std::filesystem;
    if (config.registryFilePath.empty()) return;
    const fs::path regPath(config.registryFilePath);
    if (regPath.is_relative()) {
        const fs::path appDir = userAppDataDir();
        if (!appDir.empty()) {
            std::error_code ec;
            fs::create_directories(appDir, ec);
            config.registryFilePath = (appDir / regPath).string();
        }
    }
#else
    (void)config;
#endif
}

}

std::string ConfigLoader::resolveDefaultConfigPath(const std::string& selfBinaryPath) {
    namespace fs = std::filesystem;
    if (const char* envConfig = std::getenv("MDAQ_CONFIG"); envConfig && *envConfig) {
        return std::string(envConfig);
    }
#ifdef _WIN32
    const fs::path userDir = userAppDataDir();
    if (!userDir.empty()) {
        const fs::path userConfig = userDir / "mdaq.conf";
        if (fs::exists(userConfig)) return fs::absolute(userConfig).string();
    }
#endif
    if (fs::exists("mdaq.conf"))       return fs::absolute("mdaq.conf").string();
    if (fs::exists("../mdaq.conf"))    return fs::absolute("../mdaq.conf").string();
    if (fs::exists("../../mdaq.conf")) return fs::absolute("../../mdaq.conf").string();

    if (!selfBinaryPath.empty()) {
        const fs::path exeDir = fs::path(selfBinaryPath).parent_path();
        if (!exeDir.empty()) {
            const fs::path besideExe = exeDir / "mdaq.conf";
            if (fs::exists(besideExe)) return fs::absolute(besideExe).string();
        }
    }

#ifdef _WIN32
    if (!userDir.empty()) {
        std::error_code ec;
        fs::create_directories(userDir, ec);
        return (userDir / "mdaq.conf").string();
    }
#endif
    return fs::absolute("mdaq.conf").string();
}

std::string ConfigLoader::resolveWritableConfigPath(const std::string& currentConfigPath) {
    namespace fs = std::filesystem;
    if (!currentConfigPath.empty()) {
        std::ofstream probe(currentConfigPath, std::ios::app);
        if (probe.is_open()) return currentConfigPath;
    }
#ifdef _WIN32
    const fs::path userDir = userAppDataDir();
    if (!userDir.empty()) {
        std::error_code ec;
        fs::create_directories(userDir, ec);
        return (userDir / "mdaq.conf").string();
    }
#endif
    return currentConfigPath.empty() ? fs::absolute("mdaq.conf").string() : currentConfigPath;
}

RuntimeConfig ConfigLoader::loadOrCreateDefault(const std::string& configFilePath) {
    RuntimeConfig config;
    std::ifstream inputFile(configFilePath);
    if (!inputFile.is_open()) {
        saveConfig(resolveWritableConfigPath(configFilePath), config);
        resolveWritableRegistryPath(config);
        return config;
    }

    std::string line;
    while (std::getline(inputFile, line)) {
        const auto hashPos = line.find('#');
        if (hashPos != std::string::npos) line.erase(hashPos);
        const std::string trimmed = trimWhitespace(line);
        if (trimmed.empty()) continue;

        const auto separatorPosition = trimmed.find('=');
        if (separatorPosition == std::string::npos) continue;

        const std::string key   = trimWhitespace(trimmed.substr(0, separatorPosition));
        const std::string value = trimWhitespace(trimmed.substr(separatorPosition + 1));

        try {
            if (key == "capture_mode") {
                config.captureMode = (value == "udp_socket")
                    ? CaptureMode::KernelUdpSocket
                    : CaptureMode::KernelBypass;
            } else if (key == "capture_interface") {
                config.captureInterface = value;
            } else if (key == "udp_bind_address") {
                config.udpBindAddress = value;
            } else if (key == "udp_listen_port") {
                config.udpListenPort = static_cast<uint16_t>(std::stoul(value));
            } else if (key == "daq_command_port") {
                config.daqCommandPort = static_cast<uint16_t>(std::stoul(value));
            } else if (key == "control_port") {
                config.controlPort = static_cast<uint16_t>(std::stoul(value));
            } else if (key == "enable_control_server") {
                config.enableControlServer = parseBool(value, config.enableControlServer);
            } else if (key == "udp_reuse_address") {
                config.udpReuseAddress = parseBool(value, config.udpReuseAddress);
            } else if (key == "udp_recv_buffer_kb") {
                config.udpRecvBufferKb = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 64, 65536);
            } else if (key == "socket_timeout_ms") {
                config.socketTimeoutMs = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 10, 5000);
            } else if (key == "daq_timeout_seconds") {
                config.daqTimeoutSeconds = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 1, 3600);
            } else if (key == "auto_probe_enabled") {
                config.autoProbeEnabled = parseBool(value, config.autoProbeEnabled);
            } else if (key == "auto_probe_interval_seconds") {
                config.autoProbeIntervalSec = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 1, 3600);
            } else if (key == "max_registry_slots") {
                config.maxRegistrySlots = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 1, 1024);
            } else if (key == "default_channel_count") {
                config.defaultChannelCount = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 1, 128);
            } else if (key == "persist_registry") {
                config.persistRegistry = parseBool(value, config.persistRegistry);
            } else if (key == "registry_file_path") {
                config.registryFilePath = value;
            } else if (key == "ui_refresh_ms") {
                config.uiRefreshMs = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 33, 5000);
            } else if (key == "graph_refresh_ms") {
                config.graphRefreshMs = std::clamp<uint32_t>(static_cast<uint32_t>(std::stoul(value)), 16, 2000);
            }
        } catch (...) {}
    }

    resolveWritableRegistryPath(config);
    return config;
}

bool ConfigLoader::saveConfig(const std::string& configFilePath, const RuntimeConfig& config) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path targetPath(configFilePath);
    if (targetPath.has_parent_path()) {
        fs::create_directories(targetPath.parent_path(), ec);
    }

    std::ofstream outputFile(configFilePath, std::ios::trunc);
    if (!outputFile.is_open()) return false;

    outputFile
        << "capture_mode=" << (config.captureMode == CaptureMode::KernelBypass ? "kernel_bypass" : "udp_socket") << "\n"
        << "capture_interface=" << config.captureInterface << "\n"
        << "udp_bind_address=" << config.udpBindAddress << "\n"
        << "udp_listen_port=" << config.udpListenPort << "\n"
        << "daq_command_port=" << config.daqCommandPort << "\n"
        << "control_port=" << config.controlPort << "\n"
        << "enable_control_server=" << (config.enableControlServer ? "true" : "false") << "\n"
        << "udp_reuse_address=" << (config.udpReuseAddress ? "true" : "false") << "\n"
        << "udp_recv_buffer_kb=" << config.udpRecvBufferKb << "\n"
        << "socket_timeout_ms=" << config.socketTimeoutMs << "\n"
        << "daq_timeout_seconds=" << config.daqTimeoutSeconds << "\n"
        << "auto_probe_enabled=" << (config.autoProbeEnabled ? "true" : "false") << "\n"
        << "auto_probe_interval_seconds=" << config.autoProbeIntervalSec << "\n"
        << "max_registry_slots=" << config.maxRegistrySlots << "\n"
        << "default_channel_count=" << config.defaultChannelCount << "\n"
        << "persist_registry=" << (config.persistRegistry ? "true" : "false") << "\n"
        << "registry_file_path=" << config.registryFilePath << "\n"
        << "ui_refresh_ms=" << config.uiRefreshMs << "\n"
        << "graph_refresh_ms=" << config.graphRefreshMs << "\n";
    return true;
}

}
