#pragma once

#include "mdaq/Types.hpp"
#include <string>

namespace mdaq {

class ConfigLoader {
public:
    static std::string   resolveDefaultConfigPath(const std::string& selfBinaryPath = "");
    static std::string   resolveWritableConfigPath(const std::string& currentConfigPath);
    static RuntimeConfig loadOrCreateDefault(const std::string& configFilePath);
    static bool          saveConfig(const std::string& configFilePath, const RuntimeConfig& config);
};

}
