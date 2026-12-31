#pragma once

#include "mdaq/Types.hpp"
#include <string>

namespace mdaq {

class ConfigLoader {
public:
    static RuntimeConfig loadOrCreateDefault(const std::string& configFilePath);
    static bool saveConfig(const std::string& configFilePath, const RuntimeConfig& config);
};

}
