#include "mdaq/ConfigLoader.hpp"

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

void resolveWritableRegistryPath(RuntimeConfig& config) {
#ifdef _WIN32
    namespace fs = std::filesystem;
    if (config.registryFilePath.empty()) return;
    const fs::path regPath(config.registryFilePath);
    if (regPath.is_relative()) {
        if (const char* localAppData = std::getenv("LOCALAPPDATA"); localAppData && *localAppData) {
            const fs::path appDir = fs::path(localAppData) / "mdaq";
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

RuntimeConfig ConfigLoader::loadOrCreateDefault(const std::string& configFilePath) {
    RuntimeConfig config;
    std::ifstream inputFile(configFilePath);
    if (!inputFile.is_open()) {
        saveConfig(configFilePath, config);
        resolveWritableRegistryPath(config);
        return config;
    }

    std::string line;
    while (std::getline(inputFile, line)) {
        const std::string trimmed = trimWhitespace(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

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
            } else if (key == "daq_timeout_seconds") {
                config.daqTimeoutSeconds = static_cast<uint32_t>(std::stoul(value));
            } else if (key == "max_registry_slots") {
                config.maxRegistrySlots = static_cast<uint32_t>(std::stoul(value));
            } else if (key == "default_channel_count") {
                config.defaultChannelCount = static_cast<uint32_t>(std::stoul(value));
            } else if (key == "registry_file_path") {
                config.registryFilePath = value;
            }
        } catch (...) {}
    }

    resolveWritableRegistryPath(config);
    return config;
}

bool ConfigLoader::saveConfig(const std::string& configFilePath, const RuntimeConfig& config) {
    std::ofstream outputFile(configFilePath);
    if (!outputFile.is_open()) return false;

    outputFile
        << "capture_mode=" << (config.captureMode == CaptureMode::KernelBypass ? "kernel_bypass" : "udp_socket") << "\n"
        << "capture_interface=" << config.captureInterface << "\n"
        << "udp_bind_address=" << config.udpBindAddress << "\n"
        << "udp_listen_port=" << config.udpListenPort << "\n"
        << "daq_command_port=" << config.daqCommandPort << "\n"
        << "control_port=" << config.controlPort << "\n"
        << "daq_timeout_seconds=" << config.daqTimeoutSeconds << "\n"
        << "max_registry_slots=" << config.maxRegistrySlots << "\n"
        << "default_channel_count=" << config.defaultChannelCount << "\n"
        << "registry_file_path=" << config.registryFilePath << "\n";
    return true;
}

}
