#include "mdaq/ConfigLoader.hpp"
#include "mdaq/DaqEngine.hpp"
#include "mdaq/PacketCodec.hpp"
#include "mdaq_version.hpp"

#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
#else
    #include <limits.h>
    #include <unistd.h>
#endif

namespace {

volatile std::sig_atomic_t gShutdownRequested = 0;
std::atomic<bool>          gShutdownDone{false};

void handleStopSignal(int) {
    gShutdownRequested = 1;
}

#ifdef _WIN32
BOOL WINAPI handleConsoleCtrl(DWORD ctrlType) {
    switch (ctrlType) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            gShutdownRequested = 1;
            if (ctrlType == CTRL_CLOSE_EVENT || ctrlType == CTRL_LOGOFF_EVENT || ctrlType == CTRL_SHUTDOWN_EVENT) {
                for (int waitTick = 0; waitTick < 40 && !gShutdownDone.load(); ++waitTick) {
                    Sleep(50);
                }
            }
            return TRUE;
        default:
            return FALSE;
    }
}

std::string escapePowerShellSingleQuoted(const std::string& input) {
    std::string escaped;
    escaped.reserve(input.size());
    for (char ch : input) {
        if (ch == '\'') escaped += "''";
        else escaped.push_back(ch);
    }
    return escaped;
}
#endif

std::string resolveSelfExecutablePath(const char* argv0) {
    namespace fs = std::filesystem;
#ifdef _WIN32
    char pathBuffer[MAX_PATH]{};
    const DWORD length = GetModuleFileNameA(nullptr, pathBuffer, MAX_PATH);
    if (length > 0) return std::string(pathBuffer, length);
#else
    char pathBuffer[PATH_MAX]{};
    const ssize_t length = ::readlink("/proc/self/exe", pathBuffer, sizeof(pathBuffer) - 1);
    if (length > 0) return std::string(pathBuffer, static_cast<size_t>(length));
#endif
    std::error_code errorCode;
    const auto canonicalPath = fs::weakly_canonical(fs::path(argv0), errorCode);
    return errorCode ? std::string(argv0) : canonicalPath.string();
}

std::string resolveDefaultConfigPath(const std::string& selfBinaryPath) {
    namespace fs = std::filesystem;
    if (const char* envConfig = std::getenv("MDAQ_CONFIG"); envConfig && *envConfig) {
        return std::string(envConfig);
    }
    if (fs::exists("mdaq.conf"))       return fs::absolute("mdaq.conf").string();
    if (fs::exists("../mdaq.conf"))    return fs::absolute("../mdaq.conf").string();
    if (fs::exists("../../mdaq.conf")) return fs::absolute("../../mdaq.conf").string();

    const fs::path exeDir = fs::path(selfBinaryPath).parent_path();
    if (!exeDir.empty()) {
        const fs::path besideExe = exeDir / "mdaq.conf";
        if (fs::exists(besideExe)) return fs::absolute(besideExe).string();
    }

    return fs::absolute("mdaq.conf").string();
}

void printHelpMenu() {
    std::cout
        << "mdaq " << MDAQ_VERSION_STRING << " - Channel-Wise Ethernet DAQ CLI\n\n"
        << "Usage:\n"
        << "  mdaq                      Launch activated (mdaq) zsh/PowerShell environment\n"
        << "  check <daq> <ch|all>      Send status check + flush to DAQ (ch 0..79 or 'all')\n"
        << "  flush <daq>               Send flush command to DAQ\n"
        << "  ip <daq>                  Print registered IP address (other 'ip' args pass to OS on Linux)\n"
        << "  mac <daq>                 Print registered MAC address for DAQ slot\n"
        << "  list / daqs               List all active DAQs in registry\n"
        << "  status <daq>              Show per-channel status, counter & metrics for a DAQ\n"
        << "  stats                     Show aggregate packet/grain/error/channel stats\n"
        << "  daemon                    Run headless listener & local control server\n"
        << "  version / --version       Show version string\n"
        << "  help / --help             Show this help message\n"
        << "  deactivate / exit         Leave the (mdaq) shell environment\n\n"
        << "Options:\n"
        << "  --config <path>           Path to mdaq.conf\n"
        << "  --bind <ip>               Override udp_bind_address\n"
        << "  --port <port>             Override udp_listen_port\n"
        << "  --cmd-port <port>         Override daq_command_port\n"
        << "  --control-port <port>     Override control_port\n"
        << "  --reuse-addr              Enable SO_REUSEADDR\n"
        << "  --no-reuse-addr           Disable SO_REUSEADDR\n"
        << "  --capture-mode <mode>     kernel_bypass or udp_socket\n"
        << "  --interface <name>        Capture interface (auto, eth0, ...)\n";
}

int launchActivatedShell(const std::string& selfBinaryPath, const std::string& configPath) {
    namespace fs = std::filesystem;

#ifdef _WIN32
    const fs::path tempPs1Path =
        fs::temp_directory_path() / ("mdaq_ps_" + std::to_string(GetCurrentProcessId()) + ".ps1");
    {
        std::ofstream psFile(tempPs1Path, std::ios::trunc);
        if (!psFile.is_open()) {
            std::cerr << "Error: could not create temporary PowerShell activation script.\n";
            return 1;
        }
        psFile
            << "$env:MDAQ_BIN = '" << escapePowerShellSingleQuoted(selfBinaryPath) << "'\n"
            << "$env:MDAQ_CONFIG = '" << escapePowerShellSingleQuoted(configPath) << "'\n"
            << "$global:_MdaqOldPrompt = $function:prompt\n"
            << "function global:prompt { '(mdaq) ' + (& $global:_MdaqOldPrompt) }\n"
            << "function global:check  { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG check @args }\n"
            << "function global:flush  { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG flush @args }\n"
            << "function global:ip     { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG ip @args }\n"
            << "function global:mac    { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG mac @args }\n"
            << "function global:daqs   { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG list @args }\n"
            << "function global:list   { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG list @args }\n"
            << "function global:status { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG status @args }\n"
            << "function global:stats  { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG stats @args }\n"
            << "function global:daemon { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG daemon @args }\n"
            << "function global:help   { & $env:MDAQ_BIN --config $env:MDAQ_CONFIG help }\n"
            << "function global:deactivate { exit 0 }\n"
            << "Write-Host 'mdaq environment active - type help for commands, deactivate to leave.' -ForegroundColor Cyan\n";
    }

    const std::string commandLine =
        "powershell.exe -NoLogo -NoExit -ExecutionPolicy Bypass -File \"" + tempPs1Path.string() + "\"";
    std::vector<char> mutableCommandLine(commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back('\0');

    STARTUPINFOA startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    PROCESS_INFORMATION processInfo{};

    DWORD exitCode = 1;
    if (CreateProcessA(
            nullptr,
            mutableCommandLine.data(),
            nullptr,
            nullptr,
            TRUE,
            0,
            nullptr,
            nullptr,
            &startupInfo,
            &processInfo
        )) {
        SetConsoleCtrlHandler(nullptr, TRUE);
        WaitForSingleObject(processInfo.hProcess, INFINITE);
        GetExitCodeProcess(processInfo.hProcess, &exitCode);
        SetConsoleCtrlHandler(nullptr, FALSE);
        CloseHandle(processInfo.hThread);
        CloseHandle(processInfo.hProcess);
    } else {
        std::cerr << "Error: could not launch powershell.exe (Win32 error " << GetLastError() << ").\n";
    }

    std::error_code removeError;
    fs::remove(tempPs1Path, removeError);
    return static_cast<int>(exitCode);
#else
    const fs::path tempZdotDir = fs::temp_directory_path() / ("mdaq_zdot_" + std::to_string(::getpid()));
    std::error_code errorCode;
    fs::create_directories(tempZdotDir, errorCode);

    const char* originalZdotEnv = std::getenv("ZDOTDIR");
    const char* homeEnv         = std::getenv("HOME");
    const std::string originalZdot = originalZdotEnv ? originalZdotEnv : "";
    const std::string realRcDir    = !originalZdot.empty() ? originalZdot : (homeEnv ? homeEnv : "");

    const fs::path zshrcPath = tempZdotDir / ".zshrc";
    {
        std::ofstream rcFile(zshrcPath);
        if (!originalZdot.empty()) {
            rcFile << "export ZDOTDIR=\"" << originalZdot << "\"\n";
        } else {
            rcFile << "unset ZDOTDIR\n";
        }
        if (!realRcDir.empty()) {
            rcFile << "[[ -f \"" << realRcDir << "/.zshrc\" ]] && source \"" << realRcDir << "/.zshrc\"\n";
        }
        rcFile << "\n"
               << "export MDAQ_BIN=\"" << selfBinaryPath << "\"\n"
               << "export MDAQ_CONFIG=\"" << configPath << "\"\n"
               << "export MDAQ_ENV_ACTIVE=1\n"
               << "PROMPT=\"(mdaq) ${PROMPT:-}\"\n"
               << "unalias check flush mac ip daqs list status stats daemon help deactivate 2>/dev/null\n"
               << "check()      { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" check \"$@\"; }\n"
               << "flush()      { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" flush \"$@\"; }\n"
               << "mac()        { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" mac \"$@\"; }\n"
               << "daqs()       { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" list \"$@\"; }\n"
               << "list()       { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" list \"$@\"; }\n"
               << "status()     { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" status \"$@\"; }\n"
               << "stats()      { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" stats \"$@\"; }\n"
               << "daemon()     { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" daemon \"$@\"; }\n"
               << "help()       { \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" help; }\n"
               << "deactivate() { exit 0; }\n"
               << "ip() {\n"
               << "    if [[ $# -eq 1 && \"$1\" == <-> ]]; then\n"
               << "        \"$MDAQ_BIN\" --config \"$MDAQ_CONFIG\" ip \"$1\"\n"
               << "    else\n"
               << "        command ip \"$@\"\n"
               << "    fi\n"
               << "}\n"
               << "zshexit() { rm -rf \"" << tempZdotDir.string() << "\" 2>/dev/null; }\n"
               << "print -P \"%F{blue}mdaq%f environment active - type %Bhelp%b for commands, %Bdeactivate%b or %Bexit%b to leave.\"\n";
    }

    ::setenv("ZDOTDIR", tempZdotDir.c_str(), 1);
    const char* shellEnv = std::getenv("SHELL");
    const std::string shellBinary = (shellEnv && std::string(shellEnv).find("zsh") != std::string::npos)
        ? shellEnv
        : "zsh";

    char* shellArgs[] = { const_cast<char*>(shellBinary.c_str()), const_cast<char*>("-i"), nullptr };
    ::execvp(shellBinary.c_str(), shellArgs);
    std::cerr << "Error: could not launch zsh.\n";
    return 1;
#endif
}

std::string runOfflineFallback(const mdaq::RuntimeConfig& config, const std::string& commandLine) {
    mdaq::DaqRegistry offlineRegistry(config);
    offlineRegistry.loadFromDisk();

    std::istringstream tokens(commandLine);
    std::string verb;
    tokens >> verb;

    if (verb == "IP") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: ip <daq_id>";
        const auto record = offlineRegistry.findBySlotId(slotId);
        return record ? record->ipAddress : ("DAQ " + std::to_string(slotId) + " not in saved registry");
    }
    if (verb == "MAC") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: mac <daq_id>";
        const auto record = offlineRegistry.findBySlotId(slotId);
        return record ? record->macAddress : ("DAQ " + std::to_string(slotId) + " not in saved registry");
    }
    if (verb == "CHECK") {
        uint32_t slotId = 0;
        std::string target;
        if (!(tokens >> slotId >> target)) return "Usage: check <daq_id> <channel|all>";
        const auto record = offlineRegistry.findBySlotId(slotId);
        if (!record) return "DAQ " + std::to_string(slotId) + " not in saved registry";

        std::vector<uint8_t> packet;
        if (target == "all" || target == "ALL") {
            packet = mdaq::PacketCodec::encodeFullStatusCheckRequest(0);
        } else {
            try {
                packet = mdaq::PacketCodec::encodeChannelCheckRequest(0, static_cast<uint8_t>(std::stoul(target)));
            } catch (...) {
                return "Usage: check <daq_id> <channel|all>";
            }
        }

        mdaq::SocketSubsystemGuard guard;
        mdaq::UdpSocket oneShotSocket;
        oneShotSocket.openUnbound();
        const bool isLoopbackSamePort = (record->ipAddress.rfind("127.", 0) == 0 && config.daqCommandPort == config.udpListenPort);
        const uint16_t port = (config.daqCommandPort == 0 || isLoopbackSamePort) ? record->sourcePort : config.daqCommandPort;
        oneShotSocket.sendDatagram(record->ipAddress, port, packet.data(), packet.size());
        return "Sent direct check to DAQ " + std::to_string(slotId) + " (" + record->ipAddress + ":" + std::to_string(port) + ") target=" + target + " [daemon offline]";
    }
    if (verb == "FLUSH") {
        uint32_t slotId = 0;
        if (!(tokens >> slotId)) return "Usage: flush <daq_id>";
        const auto record = offlineRegistry.findBySlotId(slotId);
        if (!record) return "DAQ " + std::to_string(slotId) + " not in saved registry";

        mdaq::SocketSubsystemGuard guard;
        mdaq::UdpSocket oneShotSocket;
        oneShotSocket.openUnbound();
        const auto packet = mdaq::PacketCodec::encodeFlushRequest(0);
        const bool isLoopbackSamePort = (record->ipAddress.rfind("127.", 0) == 0 && config.daqCommandPort == config.udpListenPort);
        const uint16_t port = (config.daqCommandPort == 0 || isLoopbackSamePort) ? record->sourcePort : config.daqCommandPort;
        oneShotSocket.sendDatagram(record->ipAddress, port, packet.data(), packet.size());
        return "Sent direct flush to DAQ " + std::to_string(slotId) + " (" + record->ipAddress + ":" + std::to_string(port) + ") [daemon offline]";
    }
    if (verb == "LIST") {
        const auto daqs = offlineRegistry.snapshotAllSummaries();
        if (daqs.empty()) return "No saved DAQs (daemon offline).";
        std::ostringstream output;
        output << "[Offline Registry Snapshot]\n";
        for (const auto& daq : daqs) {
            output << daq.alias() << "  " << daq.ipAddress << "  " << daq.macAddress << "\n";
        }
        return output.str();
    }
    return "No active mdaq daemon/GUI detected on port " + std::to_string(config.controlPort) + ".";
}

std::string dispatchQuery(const mdaq::RuntimeConfig& config, const std::string& wireCommand) {
    std::string response;
    if (mdaq::DaqEngine::sendLocalControlQuery(config.controlPort, wireCommand, response)) {
        return response;
    }
    return runOfflineFallback(config, wireCommand);
}

}

int main(int argc, char* argv[]) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    const std::string selfBinaryPath = resolveSelfExecutablePath(argv[0]);
    std::string configPath = mdaq::ConfigLoader::resolveDefaultConfigPath(selfBinaryPath);
    std::vector<std::string> positionalArgs;

    std::string overrideBind;
    std::string overrideCaptureMode;
    std::string overrideInterface;
    int overridePort        = -1;
    int overrideCmdPort     = -1;
    int overrideControlPort = -1;
    int overrideReuseAddr   = -1;

    for (int index = 1; index < argc; ++index) {
        const std::string arg = argv[index];
        if (arg == "--config" && index + 1 < argc) {
            configPath = argv[++index];
        } else if (arg == "--bind" && index + 1 < argc) {
            overrideBind = argv[++index];
        } else if (arg == "--port" && index + 1 < argc) {
            overridePort = std::stoi(argv[++index]);
        } else if (arg == "--cmd-port" && index + 1 < argc) {
            overrideCmdPort = std::stoi(argv[++index]);
        } else if (arg == "--control-port" && index + 1 < argc) {
            overrideControlPort = std::stoi(argv[++index]);
        } else if (arg == "--capture-mode" && index + 1 < argc) {
            overrideCaptureMode = argv[++index];
        } else if (arg == "--interface" && index + 1 < argc) {
            overrideInterface = argv[++index];
        } else if (arg == "--reuse-addr") {
            overrideReuseAddr = 1;
        } else if (arg == "--no-reuse-addr") {
            overrideReuseAddr = 0;
        } else {
            positionalArgs.push_back(arg);
        }
    }

    if (positionalArgs.empty()) {
        return launchActivatedShell(selfBinaryPath, configPath);
    }

    const std::string command = positionalArgs[0];
    if (command == "help" || command == "--help" || command == "-h") {
        printHelpMenu();
        return 0;
    }
    if (command == "version" || command == "--version" || command == "-v") {
        std::cout << "mdaq " << MDAQ_VERSION_STRING << "\n";
        return 0;
    }

    mdaq::RuntimeConfig config = mdaq::ConfigLoader::loadOrCreateDefault(configPath);
    if (!overrideBind.empty())        config.udpBindAddress = overrideBind;
    if (overridePort >= 0)            config.udpListenPort  = static_cast<uint16_t>(overridePort);
    if (overrideCmdPort >= 0)         config.daqCommandPort = static_cast<uint16_t>(overrideCmdPort);
    if (overrideControlPort >= 0)     config.controlPort    = static_cast<uint16_t>(overrideControlPort);
    if (overrideReuseAddr >= 0)       config.udpReuseAddress = (overrideReuseAddr == 1);
    if (!overrideInterface.empty())   config.captureInterface = overrideInterface;
    if (!overrideCaptureMode.empty()) {
        config.captureMode = (overrideCaptureMode == "udp_socket")
            ? mdaq::CaptureMode::KernelUdpSocket
            : mdaq::CaptureMode::KernelBypass;
    }

    if (command == "daemon") {
        std::signal(SIGINT, handleStopSignal);
        std::signal(SIGTERM, handleStopSignal);
#ifdef _WIN32
        SetConsoleCtrlHandler(handleConsoleCtrl, TRUE);
#endif

        mdaq::DaqEngine engine(config);
        if (!engine.start(true)) {
            std::cerr << (engine.startupWarningMessage().empty()
                ? ("Failed to start transport on port " + std::to_string(config.udpListenPort))
                : engine.startupWarningMessage()) << "\n";
            gShutdownDone.store(true);
            return 1;
        }
        if (!engine.startupWarningMessage().empty()) {
            std::cerr << "WARNING: " << engine.startupWarningMessage() << "\n";
        }
        std::cout << "mdaq daemon listening on " << engine.activeTransportLabel()
                  << " | control :" << config.controlPort
                  << " | timeout " << config.daqTimeoutSeconds << "s\n";

        while (!gShutdownRequested) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        engine.stop();
        gShutdownDone.store(true);
        std::cout << "mdaq daemon stopped.\n";
        return 0;
    }

    std::string uppercaseVerb = command;
    for (char& character : uppercaseVerb) {
        character = static_cast<char>(std::toupper(static_cast<unsigned char>(character)));
    }
    if (uppercaseVerb == "DAQS") uppercaseVerb = "LIST";

    std::ostringstream wireCommand;
    wireCommand << uppercaseVerb;
    for (size_t index = 1; index < positionalArgs.size(); ++index) {
        wireCommand << " " << positionalArgs[index];
    }

    std::cout << dispatchQuery(config, wireCommand.str()) << "\n";
    return 0;
}
