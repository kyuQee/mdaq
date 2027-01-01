#include "mdaq/PlatformSocket.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <vector>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <winsock2.h>
    #include <mswsock.h>
    #include <ws2tcpip.h>
    #include <iphlpapi.h>
    using NativeSocket = SOCKET;
    constexpr intptr_t kInvalidSocketHandle = static_cast<intptr_t>(INVALID_SOCKET);
#else
    #include <arpa/inet.h>
    #include <netinet/in.h>
    #include <sys/socket.h>
    #include <sys/time.h>
    #include <unistd.h>
    #ifdef __linux__
        #include <ifaddrs.h>
        #include <linux/filter.h>
        #include <linux/if_ether.h>
        #include <linux/if_packet.h>
        #include <net/if.h>
        #include <sys/ioctl.h>
    #endif
    using NativeSocket = int;
    constexpr intptr_t kInvalidSocketHandle = -1;
#endif

namespace mdaq {

namespace {

constexpr size_t kRawFrameSlotBytes   = 2048;
constexpr size_t kEthernetHeaderBytes = 14;
constexpr size_t kUdpHeaderBytes      = 8;

std::string formatSocketError(int code) {
#ifdef _WIN32
    std::string hint;
    switch (code) {
        case WSAEACCES:        hint = " (port excluded by Hyper-V/WinNAT or permission denied)"; break;
        case WSAEADDRINUSE:    hint = " (port already in use by another process)"; break;
        case WSAEADDRNOTAVAIL: hint = " (bind address not assigned to any local interface)"; break;
        default: break;
    }
    return "WSA error " + std::to_string(code) + hint;
#else
    return std::string(std::strerror(code)) + " (errno " + std::to_string(code) + ")";
#endif
}

uint16_t readNetwork16(const uint8_t* bytes) {
    return static_cast<uint16_t>((static_cast<uint16_t>(bytes[0]) << 8) | bytes[1]);
}

void writeNetwork16(uint8_t* destination, uint16_t value) {
    destination[0] = static_cast<uint8_t>((value >> 8) & 0xFFU);
    destination[1] = static_cast<uint8_t>(value & 0xFFU);
}

uint64_t packMacBytes(const uint8_t* macBytes) {
    return (static_cast<uint64_t>(macBytes[0]) << 40) |
           (static_cast<uint64_t>(macBytes[1]) << 32) |
           (static_cast<uint64_t>(macBytes[2]) << 24) |
           (static_cast<uint64_t>(macBytes[3]) << 16) |
           (static_cast<uint64_t>(macBytes[4]) << 8)  |
            static_cast<uint64_t>(macBytes[5]);
}

uint16_t computeIpv4HeaderChecksum(const uint8_t* headerBytes, size_t headerLength) {
    uint32_t accumulator = 0;
    for (size_t offset = 0; offset + 1 < headerLength; offset += 2) {
        accumulator += readNetwork16(headerBytes + offset);
    }
    while (accumulator >> 16) {
        accumulator = (accumulator & 0xFFFFU) + (accumulator >> 16);
    }
    return static_cast<uint16_t>(~accumulator);
}

bool parseEthernetUdpFrame(
    const uint8_t* frameBytes,
    size_t         totalFrameBytes,
    uint16_t       targetUdpPort,
    uint32_t       interfaceIndex,
    RawUdpFrame&   outFrame
) {
    if (!frameBytes || totalFrameBytes <= kEthernetHeaderBytes + 20 + kUdpHeaderBytes) return false;

    size_t   l3Offset  = kEthernetHeaderBytes;
    uint16_t etherType = readNetwork16(frameBytes + 12);
    if (etherType == 0x8100 || etherType == 0x88A8) {
        if (totalFrameBytes <= kEthernetHeaderBytes + 4 + 20 + kUdpHeaderBytes) return false;
        etherType = readNetwork16(frameBytes + 16);
        l3Offset += 4;
    }
    if (etherType != 0x0800) return false;

    const uint8_t* ipv4Header     = frameBytes + l3Offset;
    const size_t   ipv4HeaderSize = static_cast<size_t>(ipv4Header[0] & 0x0FU) * 4;
    if ((ipv4Header[0] >> 4) != 4 || ipv4HeaderSize < 20 || ipv4Header[9] != IPPROTO_UDP) return false;
    if ((readNetwork16(ipv4Header + 6) & 0x1FFFU) != 0) return false;

    const size_t udpOffset = l3Offset + ipv4HeaderSize;
    if (udpOffset + kUdpHeaderBytes > totalFrameBytes) return false;

    const uint8_t* udpHeader       = frameBytes + udpOffset;
    const uint16_t sourcePort      = readNetwork16(udpHeader);
    const uint16_t destinationPort = readNetwork16(udpHeader + 2);
    const uint16_t udpTotalBytes   = readNetwork16(udpHeader + 4);
    if (destinationPort != targetUdpPort || udpTotalBytes < kUdpHeaderBytes) return false;

    const size_t payloadOffset    = udpOffset + kUdpHeaderBytes;
    const size_t availableBytes   = totalFrameBytes - payloadOffset;
    const size_t declaredPayBytes = static_cast<size_t>(udpTotalBytes - kUdpHeaderBytes);
    const size_t copyLength       = std::min({ declaredPayBytes, availableBytes, outFrame.payload.size() });
    if (copyLength == 0) return false;

    std::memcpy(&outFrame.senderIpv4NetworkOrder, ipv4Header + 12, 4);
    outFrame.senderMacPacked = packMacBytes(frameBytes + 6);
    outFrame.senderPort      = sourcePort;
    outFrame.interfaceIndex  = interfaceIndex;
    outFrame.payloadLength   = static_cast<uint16_t>(copyLength);
    std::memcpy(outFrame.payload.data(), frameBytes + payloadOffset, copyLength);
    return true;
}

size_t buildEthernetUdpFrame(
    const uint8_t              sourceMac[6],
    const uint8_t              sourceIpv4[4],
    const std::string&         destinationMac,
    const std::string&         destinationIp,
    uint16_t                   sourcePort,
    uint16_t                   destinationPort,
    const uint8_t*             payloadData,
    size_t                     payloadLength,
    std::array<uint8_t, 1514>& outFrame,
    uint8_t                    outTargetMac[6]
) {
    const uint64_t packedTargetMac = parseMacToPacked(destinationMac);
    if (packedTargetMac == 0 || !payloadData || payloadLength == 0) return 0;

    outTargetMac[0] = static_cast<uint8_t>((packedTargetMac >> 40) & 0xFFU);
    outTargetMac[1] = static_cast<uint8_t>((packedTargetMac >> 32) & 0xFFU);
    outTargetMac[2] = static_cast<uint8_t>((packedTargetMac >> 24) & 0xFFU);
    outTargetMac[3] = static_cast<uint8_t>((packedTargetMac >> 16) & 0xFFU);
    outTargetMac[4] = static_cast<uint8_t>((packedTargetMac >> 8)  & 0xFFU);
    outTargetMac[5] = static_cast<uint8_t>(packedTargetMac & 0xFFU);

    in_addr targetIpv4{};
    if (inet_pton(AF_INET, destinationIp.c_str(), &targetIpv4) != 1) return 0;

    constexpr size_t ipv4HeaderBytes = 20;
    const size_t udpTotalBytes       = kUdpHeaderBytes + payloadLength;
    const size_t ipv4TotalBytes      = ipv4HeaderBytes + udpTotalBytes;
    const size_t totalFrameBytes     = kEthernetHeaderBytes + ipv4TotalBytes;
    if (totalFrameBytes > outFrame.size()) return 0;

    outFrame.fill(0);
    std::memcpy(outFrame.data(), outTargetMac, 6);
    std::memcpy(outFrame.data() + 6, sourceMac, 6);
    writeNetwork16(outFrame.data() + 12, 0x0800);

    uint8_t* ipv4Header = outFrame.data() + kEthernetHeaderBytes;
    ipv4Header[0] = 0x45;
    ipv4Header[1] = 0x00;
    writeNetwork16(ipv4Header + 2, static_cast<uint16_t>(ipv4TotalBytes));
    writeNetwork16(ipv4Header + 4, 0);
    writeNetwork16(ipv4Header + 6, 0x4000);
    ipv4Header[8] = 64;
    ipv4Header[9] = IPPROTO_UDP;
    std::memcpy(ipv4Header + 12, sourceIpv4, 4);
    std::memcpy(ipv4Header + 16, &targetIpv4.s_addr, 4);
    writeNetwork16(ipv4Header + 10, computeIpv4HeaderChecksum(ipv4Header, ipv4HeaderBytes));

    uint8_t* udpHeader = ipv4Header + ipv4HeaderBytes;
    writeNetwork16(udpHeader, sourcePort);
    writeNetwork16(udpHeader + 2, destinationPort);
    writeNetwork16(udpHeader + 4, static_cast<uint16_t>(udpTotalBytes));
    writeNetwork16(udpHeader + 6, 0);
    std::memcpy(udpHeader + kUdpHeaderBytes, payloadData, payloadLength);

    return std::max<size_t>(totalFrameBytes, 60);
}

#ifdef _WIN32

struct PcapPkthdr {
    timeval  ts;
    uint32_t caplen;
    uint32_t len;
};

struct PcapBpfProgram {
    unsigned int bf_len;
    void*        bf_insns;
};

struct PcapAddr {
    PcapAddr* next;
    sockaddr* addr;
    sockaddr* netmask;
    sockaddr* broadaddr;
    sockaddr* dstaddr;
};

struct PcapIf {
    PcapIf*      next;
    char*        name;
    char*        description;
    PcapAddr*    addresses;
    unsigned int flags;
};

struct NpcapApi {
    HMODULE module = nullptr;
    bool    loaded = false;

    int         (*findalldevs)(PcapIf**, char*)                                       = nullptr;
    void        (*freealldevs)(PcapIf*)                                               = nullptr;
    void*       (*create)(const char*, char*)                                         = nullptr;
    int         (*set_snaplen)(void*, int)                                            = nullptr;
    int         (*set_promisc)(void*, int)                                            = nullptr;
    int         (*set_timeout)(void*, int)                                            = nullptr;
    int         (*set_immediate_mode)(void*, int)                                     = nullptr;
    int         (*set_buffer_size)(void*, int)                                        = nullptr;
    int         (*activate)(void*)                                                    = nullptr;
    void*       (*open_live)(const char*, int, int, int, char*)                       = nullptr;
    int         (*datalink)(void*)                                                    = nullptr;
    int         (*compile)(void*, PcapBpfProgram*, const char*, int, uint32_t)        = nullptr;
    int         (*setfilter)(void*, PcapBpfProgram*)                                  = nullptr;
    void        (*freecode)(PcapBpfProgram*)                                          = nullptr;
    int         (*setnonblock)(void*, int, char*)                                     = nullptr;
    int         (*next_ex)(void*, PcapPkthdr**, const uint8_t**)                      = nullptr;
    int         (*sendpacket)(void*, const uint8_t*, int)                             = nullptr;
    void        (*close)(void*)                                                       = nullptr;
    const char* (*geterr)(void*)                                                      = nullptr;
};

template <typename Fn>
void loadProc(HMODULE mod, const char* name, Fn& outFn) {
    outFn = reinterpret_cast<Fn>(GetProcAddress(mod, name));
}

const NpcapApi& getNpcapApi() {
    static NpcapApi api;
    static std::once_flag initOnce;
    std::call_once(initOnce, []() {
        char sysDir[MAX_PATH]{};
        if (GetSystemDirectoryA(sysDir, MAX_PATH) > 0) {
            const std::string npcapDll = std::string(sysDir) + "\\Npcap\\wpcap.dll";
            api.module = LoadLibraryExA(npcapDll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        }
        if (!api.module) {
            api.module = LoadLibraryA("wpcap.dll");
        }
        if (!api.module) return;

        loadProc(api.module, "pcap_findalldevs",        api.findalldevs);
        loadProc(api.module, "pcap_freealldevs",        api.freealldevs);
        loadProc(api.module, "pcap_create",             api.create);
        loadProc(api.module, "pcap_set_snaplen",        api.set_snaplen);
        loadProc(api.module, "pcap_set_promisc",        api.set_promisc);
        loadProc(api.module, "pcap_set_timeout",        api.set_timeout);
        loadProc(api.module, "pcap_set_immediate_mode", api.set_immediate_mode);
        loadProc(api.module, "pcap_set_buffer_size",    api.set_buffer_size);
        loadProc(api.module, "pcap_activate",           api.activate);
        loadProc(api.module, "pcap_open_live",          api.open_live);
        loadProc(api.module, "pcap_datalink",           api.datalink);
        loadProc(api.module, "pcap_compile",            api.compile);
        loadProc(api.module, "pcap_setfilter",          api.setfilter);
        loadProc(api.module, "pcap_freecode",           api.freecode);
        loadProc(api.module, "pcap_setnonblock",        api.setnonblock);
        loadProc(api.module, "pcap_next_ex",            api.next_ex);
        loadProc(api.module, "pcap_sendpacket",         api.sendpacket);
        loadProc(api.module, "pcap_close",              api.close);
        loadProc(api.module, "pcap_geterr",             api.geterr);

        api.loaded = api.findalldevs && api.freealldevs && api.datalink &&
                     api.compile && api.setfilter && api.freecode &&
                     api.setnonblock && api.next_ex && api.sendpacket &&
                     api.close && (api.create || api.open_live);
    });
    return api;
}

std::string toLowerAscii(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return text;
}

bool containsCaseInsensitive(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return false;
    return toLowerAscii(haystack).find(toLowerAscii(needle)) != std::string::npos;
}

std::string wideToUtf8(const wchar_t* wideStr) {
    if (!wideStr || !*wideStr) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

struct WinAdapterInfo {
    std::string adapterGuid;
    std::string friendlyName;
    std::string description;
    uint8_t     mac[6]{};
    bool        hasMac     = false;
    uint8_t     ipv4[4]{};
    std::string ipv4Text;
    bool        hasIpv4    = false;
    bool        isUp       = false;
    bool        isLoopback = false;
};

std::vector<WinAdapterInfo> queryWindowsAdapters() {
    std::vector<WinAdapterInfo> result;
    ULONG bufferSize = 32 * 1024;
    std::vector<uint8_t> buffer(bufferSize);
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;

    ULONG status = GetAdaptersAddresses(
        AF_INET, flags, nullptr,
        reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &bufferSize
    );
    if (status == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(bufferSize);
        status = GetAdaptersAddresses(
            AF_INET, flags, nullptr,
            reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &bufferSize
        );
    }
    if (status != ERROR_SUCCESS) return result;

    for (auto* a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); a != nullptr; a = a->Next) {
        WinAdapterInfo info;
        info.adapterGuid  = a->AdapterName ? a->AdapterName : "";
        info.friendlyName = wideToUtf8(a->FriendlyName);
        info.description  = wideToUtf8(a->Description);
        info.isUp         = (a->OperStatus == IfOperStatusUp);
        info.isLoopback   = (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK);
        if (a->PhysicalAddressLength == 6) {
            std::memcpy(info.mac, a->PhysicalAddress, 6);
            info.hasMac = (packMacBytes(info.mac) != 0);
        }
        for (auto* u = a->FirstUnicastAddress; u != nullptr; u = u->Next) {
            if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET) {
                const auto* sin = reinterpret_cast<const sockaddr_in*>(u->Address.lpSockaddr);
                std::memcpy(info.ipv4, &sin->sin_addr.s_addr, 4);
                info.ipv4Text = formatIpv4FromNetworkOrder(sin->sin_addr.s_addr);
                info.hasIpv4  = true;
                break;
            }
        }
        if (!info.hasIpv4) {
            info.ipv4[0] = 192; info.ipv4[1] = 168; info.ipv4[2] = 1; info.ipv4[3] = 100;
        }
        result.push_back(std::move(info));
    }
    return result;
}

#endif

#ifdef __linux__
bool queryInterfaceMacAndIpv4(uint32_t interfaceIndex, uint8_t outMac[6], uint8_t outIpv4[4]) {
    char interfaceName[IF_NAMESIZE]{};
    if (!if_indextoname(interfaceIndex, interfaceName)) return false;

    const int querySocket = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (querySocket < 0) return false;

    ifreq request{};
    std::strncpy(request.ifr_name, interfaceName, IFNAMSIZ - 1);

    const bool gotMac = (::ioctl(querySocket, SIOCGIFHWADDR, &request) == 0);
    if (gotMac) std::memcpy(outMac, request.ifr_hwaddr.sa_data, 6);

    if (::ioctl(querySocket, SIOCGIFADDR, &request) == 0) {
        const auto* address = reinterpret_cast<const sockaddr_in*>(&request.ifr_addr);
        std::memcpy(outIpv4, &address->sin_addr.s_addr, 4);
    } else {
        outIpv4[0] = 192; outIpv4[1] = 168; outIpv4[2] = 1; outIpv4[3] = 100;
    }

    ::close(querySocket);
    return gotMac;
}
#endif

}

struct RawEthernetSocket::WinPcapState {
#ifdef _WIN32
    struct OpenAdapter {
        void*       handle = nullptr;
        uint8_t     sourceMac[6]{};
        bool        hasSourceMac = false;
        uint8_t     sourceIpv4[4]{ 192, 168, 1, 100 };
        std::string displayName;
    };
    std::vector<OpenAdapter> adapters;
#endif
};

std::string formatIpv4FromNetworkOrder(uint32_t ipv4NetworkOrder) {
    in_addr address{};
    address.s_addr = ipv4NetworkOrder;
    char ipStringBuffer[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &address, ipStringBuffer, sizeof(ipStringBuffer));
    return std::string(ipStringBuffer);
}

uint32_t parseIpv4ToNetworkOrder(const std::string& ipv4Text) {
    in_addr address{};
    if (inet_pton(AF_INET, ipv4Text.c_str(), &address) == 1) {
        return address.s_addr;
    }
    return 0;
}

std::string formatMacFromPacked(uint64_t macPacked) {
    char formatted[18]{};
    std::snprintf(
        formatted, sizeof(formatted), "%02x:%02x:%02x:%02x:%02x:%02x",
        static_cast<unsigned>((macPacked >> 40) & 0xFFU),
        static_cast<unsigned>((macPacked >> 32) & 0xFFU),
        static_cast<unsigned>((macPacked >> 24) & 0xFFU),
        static_cast<unsigned>((macPacked >> 16) & 0xFFU),
        static_cast<unsigned>((macPacked >> 8)  & 0xFFU),
        static_cast<unsigned>(macPacked & 0xFFU)
    );
    return std::string(formatted);
}

uint64_t parseMacToPacked(const std::string& macText) {
    unsigned int octets[6]{};
    if (std::sscanf(
            macText.c_str(), "%x:%x:%x:%x:%x:%x",
            &octets[0], &octets[1], &octets[2], &octets[3], &octets[4], &octets[5]
        ) != 6) {
        return 0;
    }
    uint64_t packed = 0;
    for (int index = 0; index < 6; ++index) {
        if (octets[index] > 0xFFU) return 0;
        packed = (packed << 8) | static_cast<uint64_t>(octets[index]);
    }
    return packed;
}

SocketSubsystemGuard::SocketSubsystemGuard() {
#ifdef _WIN32
    WSADATA wsaData{};
    WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
}

SocketSubsystemGuard::~SocketSubsystemGuard() {
#ifdef _WIN32
    WSACleanup();
#endif
}

UdpSocket::UdpSocket() : socketHandle_(kInvalidSocketHandle) {}

UdpSocket::~UdpSocket() { closeSocket(); }

bool UdpSocket::openUnbound() {
    closeSocket();
    const NativeSocket createdSocket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (static_cast<intptr_t>(createdSocket) == kInvalidSocketHandle) return false;
#ifdef _WIN32
    BOOL connReset = FALSE;
    DWORD bytesReturned = 0;
    WSAIoctl(createdSocket, SIO_UDP_CONNRESET, &connReset, sizeof(connReset),
             nullptr, 0, &bytesReturned, nullptr, nullptr);
#endif
    socketHandle_ = static_cast<intptr_t>(createdSocket);
    return true;
}

bool UdpSocket::bindToPort(
    uint16_t           port,
    const std::string& bindAddress,
    bool               reuseAddress,
    int                recvBufferBytes,
    std::string*       outError
) {
    if (!openUnbound()) {
#ifdef _WIN32
        if (outError) *outError = "socket() failed: " + formatSocketError(WSAGetLastError());
#else
        if (outError) *outError = "socket() failed: " + formatSocketError(errno);
#endif
        return false;
    }

    if (reuseAddress) {
#ifdef _WIN32
        BOOL reuseFlag = TRUE;
        setsockopt(static_cast<NativeSocket>(socketHandle_), SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&reuseFlag), sizeof(reuseFlag));
#else
        int reuseFlag = 1;
        setsockopt(static_cast<NativeSocket>(socketHandle_), SOL_SOCKET, SO_REUSEADDR,
                   reinterpret_cast<const char*>(&reuseFlag), sizeof(reuseFlag));
#endif
    }

    if (recvBufferBytes > 0) {
        setsockopt(static_cast<NativeSocket>(socketHandle_), SOL_SOCKET, SO_RCVBUF,
                   reinterpret_cast<const char*>(&recvBufferBytes), sizeof(recvBufferBytes));
    }

    sockaddr_in localAddress{};
    localAddress.sin_family = AF_INET;
    localAddress.sin_port   = htons(port);
    if (inet_pton(AF_INET, bindAddress.c_str(), &localAddress.sin_addr) != 1) {
        if (outError) *outError = "Invalid udp_bind_address: '" + bindAddress + "'";
        closeSocket();
        return false;
    }

    if (::bind(static_cast<NativeSocket>(socketHandle_),
               reinterpret_cast<sockaddr*>(&localAddress), sizeof(localAddress)) != 0) {
#ifdef _WIN32
        if (outError) *outError = formatSocketError(WSAGetLastError());
#else
        if (outError) *outError = formatSocketError(errno);
#endif
        closeSocket();
        return false;
    }
    return true;
}

bool UdpSocket::setReceiveTimeoutMs(uint32_t timeoutMs) {
    if (!isOpen()) return false;
#ifdef _WIN32
    DWORD timeoutValue = static_cast<DWORD>(timeoutMs);
    return setsockopt(static_cast<NativeSocket>(socketHandle_), SOL_SOCKET, SO_RCVTIMEO,
                      reinterpret_cast<const char*>(&timeoutValue), sizeof(timeoutValue)) == 0;
#else
    timeval timeoutValue{};
    timeoutValue.tv_sec  = static_cast<time_t>(timeoutMs / 1000);
    timeoutValue.tv_usec = static_cast<suseconds_t>((timeoutMs % 1000) * 1000);
    return setsockopt(static_cast<NativeSocket>(socketHandle_), SOL_SOCKET, SO_RCVTIMEO,
                      &timeoutValue, sizeof(timeoutValue)) == 0;
#endif
}

bool UdpSocket::receiveDatagram(uint8_t* buffer, size_t bufferCapacity, ReceivedDatagram& outMetadata) {
    if (!isOpen()) return false;

    sockaddr_in senderAddress{};
#ifdef _WIN32
    int senderLength = sizeof(senderAddress);
    const int bytesRead = ::recvfrom(static_cast<NativeSocket>(socketHandle_),
                                     reinterpret_cast<char*>(buffer), static_cast<int>(bufferCapacity), 0,
                                     reinterpret_cast<sockaddr*>(&senderAddress), &senderLength);
#else
    socklen_t senderLength = sizeof(senderAddress);
    const ssize_t bytesRead = ::recvfrom(static_cast<NativeSocket>(socketHandle_),
                                         buffer, bufferCapacity, 0,
                                         reinterpret_cast<sockaddr*>(&senderAddress), &senderLength);
#endif
    if (bytesRead <= 0) return false;

    char ipStringBuffer[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &senderAddress.sin_addr, ipStringBuffer, sizeof(ipStringBuffer));
    outMetadata.senderIp       = ipStringBuffer;
    outMetadata.senderMac.clear();
    outMetadata.senderPort     = ntohs(senderAddress.sin_port);
    outMetadata.byteCount      = static_cast<size_t>(bytesRead);
    outMetadata.interfaceIndex = 0;
    return true;
}

bool UdpSocket::sendDatagram(
    const std::string& destinationIp,
    uint16_t           destinationPort,
    const uint8_t*     data,
    size_t             byteLength
) {
    if (!isOpen()) return false;

    sockaddr_in targetAddress{};
    targetAddress.sin_family = AF_INET;
    targetAddress.sin_port   = htons(destinationPort);
    if (inet_pton(AF_INET, destinationIp.c_str(), &targetAddress.sin_addr) != 1) return false;

#ifdef _WIN32
    const int bytesSent = ::sendto(static_cast<NativeSocket>(socketHandle_),
                                   reinterpret_cast<const char*>(data), static_cast<int>(byteLength), 0,
                                   reinterpret_cast<const sockaddr*>(&targetAddress), sizeof(targetAddress));
    return bytesSent == static_cast<int>(byteLength);
#else
    const ssize_t bytesSent = ::sendto(static_cast<NativeSocket>(socketHandle_),
                                       data, byteLength, 0,
                                       reinterpret_cast<const sockaddr*>(&targetAddress), sizeof(targetAddress));
    return bytesSent == static_cast<ssize_t>(byteLength);
#endif
}

void UdpSocket::closeSocket() {
    if (!isOpen()) return;
#ifdef _WIN32
    ::closesocket(static_cast<NativeSocket>(socketHandle_));
#else
    ::close(static_cast<NativeSocket>(socketHandle_));
#endif
    socketHandle_ = kInvalidSocketHandle;
}

bool UdpSocket::isOpen() const {
    return socketHandle_ != kInvalidSocketHandle;
}

RawEthernetSocket::RawEthernetSocket() : socketHandle_(kInvalidSocketHandle) {}

RawEthernetSocket::~RawEthernetSocket() { closeSocket(); }

bool RawEthernetSocket::openForUdpPort(
    uint16_t           targetUdpPort,
    const std::string& interfaceName,
    std::string&       outErrorMessage
) {
    closeSocket();
    targetUdpPort_ = targetUdpPort;

#ifdef _WIN32
    const NpcapApi& api = getNpcapApi();
    if (!api.loaded) {
        outErrorMessage = "Npcap (wpcap.dll) not found - install Npcap from https://npcap.com";
        return false;
    }

    char errBuf[256]{};
    PcapIf* allDevs = nullptr;
    if (api.findalldevs(&allDevs, errBuf) != 0 || !allDevs) {
        outErrorMessage = std::string("Npcap pcap_findalldevs failed: ") + errBuf;
        return false;
    }

    const auto winAdapters = queryWindowsAdapters();
    const bool bindAll     = interfaceName.empty() || interfaceName == "auto" || interfaceName == "any";

    auto state = std::make_unique<WinPcapState>();
    const std::string filterExpr =
        "(udp and dst port " + std::to_string(targetUdpPort) + ") or (vlan and udp and dst port " +
        std::to_string(targetUdpPort) + ")";

    std::string lastOpenError;
    for (PcapIf* dev = allDevs; dev != nullptr; dev = dev->next) {
        if (!dev->name) continue;
        const std::string devName = dev->name;
        const std::string devDesc = dev->description ? dev->description : "";
        const bool isPcapLoopback = ((dev->flags & 0x00000001U) != 0) ||
                                    containsCaseInsensitive(devName, "loopback");
        if (isPcapLoopback) continue;

        const WinAdapterInfo* matched = nullptr;
        for (const auto& candidate : winAdapters) {
            if (!candidate.adapterGuid.empty() && containsCaseInsensitive(devName, candidate.adapterGuid)) {
                matched = &candidate;
                break;
            }
        }

        if (matched && matched->isLoopback) continue;

        if (!bindAll) {
            const bool nameMatch =
                containsCaseInsensitive(devName, interfaceName) ||
                containsCaseInsensitive(devDesc, interfaceName) ||
                (matched && (
                    containsCaseInsensitive(matched->friendlyName, interfaceName) ||
                    containsCaseInsensitive(matched->description, interfaceName) ||
                    matched->ipv4Text == interfaceName
                ));
            if (!nameMatch) continue;
        } else {
            if (matched && !matched->isUp) continue;
            if (!matched && (dev->flags & 0x00000002U) == 0) continue; // PCAP_IF_UP
        }

        void* handle = nullptr;
        if (api.create && api.set_snaplen && api.set_promisc && api.set_timeout && api.activate) {
            handle = api.create(dev->name, errBuf);
            if (handle) {
                api.set_snaplen(handle, 65535);
                api.set_promisc(handle, 1);
                api.set_timeout(handle, 10);
                if (api.set_immediate_mode) api.set_immediate_mode(handle, 1);
                if (api.set_buffer_size)    api.set_buffer_size(handle, 8 * 1024 * 1024);
                if (api.activate(handle) < 0) {
                    lastOpenError = api.geterr ? api.geterr(handle) : "pcap_activate failed";
                    api.close(handle);
                    handle = nullptr;
                }
            }
        } else if (api.open_live) {
            handle = api.open_live(dev->name, 65535, 1, 10, errBuf);
            if (!handle) lastOpenError = errBuf;
        }
        if (!handle) continue;

        if (api.datalink(handle) != 1) { // DLT_EN10MB (Ethernet)
            api.close(handle);
            continue;
        }

        PcapBpfProgram program{};
        if (api.compile(handle, &program, filterExpr.c_str(), 1, 0xFFFFFFFFU) == 0) {
            api.setfilter(handle, &program);
            api.freecode(&program);
        }

        api.setnonblock(handle, 1, errBuf);

        WinPcapState::OpenAdapter openAdapter;
        openAdapter.handle = handle;
        if (matched) {
            if (matched->hasMac) {
                std::memcpy(openAdapter.sourceMac, matched->mac, 6);
                openAdapter.hasSourceMac = true;
            }
            std::memcpy(openAdapter.sourceIpv4, matched->ipv4, 4);
            openAdapter.displayName = !matched->friendlyName.empty() ? matched->friendlyName : devDesc;
        } else {
            openAdapter.displayName = !devDesc.empty() ? devDesc : devName;
        }
        state->adapters.push_back(std::move(openAdapter));
    }

    api.freealldevs(allDevs);

    if (state->adapters.empty()) {
        outErrorMessage = bindAll
            ? ("No active Ethernet adapters opened via Npcap" + (lastOpenError.empty() ? "" : (": " + lastOpenError)))
            : ("Interface '" + interfaceName + "' not found or could not be opened via Npcap");
        return false;
    }

    std::ostringstream joined;
    for (size_t i = 0; i < state->adapters.size(); ++i) {
        if (i > 0) joined << ",";
        joined << state->adapters[i].displayName;
    }
    boundInterfaceSummary_ = "Npcap(" + joined.str() + ")";
    winPcap_               = std::move(state);
    socketHandle_          = 1;
    return true;
#elif defined(__linux__)
    const int rawFd = ::socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
    if (rawFd < 0) {
        outErrorMessage = std::string(std::strerror(errno));
        return false;
    }

    int receiveBufferBytes = 16 * 1024 * 1024;
    setsockopt(rawFd, SOL_SOCKET, SO_RCVBUF, &receiveBufferBytes, sizeof(receiveBufferBytes));

    sock_filter udpPortFilter[] = {
        BPF_STMT(BPF_LD   | BPF_H    | BPF_ABS, 12),
        BPF_JUMP(BPF_JMP  | BPF_JEQ  | BPF_K,   0x0800, 0, 8),
        BPF_STMT(BPF_LD   | BPF_B    | BPF_ABS, 23),
        BPF_JUMP(BPF_JMP  | BPF_JEQ  | BPF_K,   17, 0, 6),
        BPF_STMT(BPF_LD   | BPF_H    | BPF_ABS, 20),
        BPF_JUMP(BPF_JMP  | BPF_JSET | BPF_K,   0x1FFF, 4, 0),
        BPF_STMT(BPF_LDX  | BPF_B    | BPF_MSH, 14),
        BPF_STMT(BPF_LD   | BPF_H    | BPF_IND, 16),
        BPF_JUMP(BPF_JMP  | BPF_JEQ  | BPF_K,   targetUdpPort, 0, 1),
        BPF_STMT(BPF_RET  | BPF_K,              65535),
        BPF_STMT(BPF_RET  | BPF_K,              0)
    };
    sock_fprog filterProgram{};
    filterProgram.len    = static_cast<unsigned short>(sizeof(udpPortFilter) / sizeof(udpPortFilter[0]));
    filterProgram.filter = udpPortFilter;
    setsockopt(rawFd, SOL_SOCKET, SO_ATTACH_FILTER, &filterProgram, sizeof(filterProgram));

    const bool bindAllInterfaces = interfaceName.empty() || interfaceName == "auto" || interfaceName == "any";
    sockaddr_ll linkAddress{};
    linkAddress.sll_family   = AF_PACKET;
    linkAddress.sll_protocol = htons(ETH_P_ALL);

    if (!bindAllInterfaces) {
        const unsigned int interfaceIndex = if_nametoindex(interfaceName.c_str());
        if (interfaceIndex == 0) {
            outErrorMessage = "Interface '" + interfaceName + "' not found";
            ::close(rawFd);
            return false;
        }
        linkAddress.sll_ifindex = static_cast<int>(interfaceIndex);
        if (::bind(rawFd, reinterpret_cast<sockaddr*>(&linkAddress), sizeof(linkAddress)) != 0) {
            outErrorMessage = std::string(std::strerror(errno));
            ::close(rawFd);
            return false;
        }

        packet_mreq promiscuousRequest{};
        promiscuousRequest.mr_ifindex = static_cast<int>(interfaceIndex);
        promiscuousRequest.mr_type    = PACKET_MR_PROMISC;
        setsockopt(rawFd, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &promiscuousRequest, sizeof(promiscuousRequest));
        boundInterfaceSummary_ = interfaceName;
    } else {
        linkAddress.sll_ifindex = 0;
        if (::bind(rawFd, reinterpret_cast<sockaddr*>(&linkAddress), sizeof(linkAddress)) != 0) {
            outErrorMessage = std::string(std::strerror(errno));
            ::close(rawFd);
            return false;
        }

        std::vector<std::string> enabledNames;
        ifaddrs* interfaceList = nullptr;
        if (getifaddrs(&interfaceList) == 0 && interfaceList) {
            for (ifaddrs* entry = interfaceList; entry != nullptr; entry = entry->ifa_next) {
                if (!entry->ifa_name || !entry->ifa_addr || entry->ifa_addr->sa_family != AF_PACKET) continue;
                const bool isLoopback = (entry->ifa_flags & IFF_LOOPBACK) != 0;
                const bool isUp       = (entry->ifa_flags & IFF_UP) != 0;
                if (isLoopback || !isUp) continue;

                const unsigned int interfaceIndex = if_nametoindex(entry->ifa_name);
                if (interfaceIndex == 0) continue;

                packet_mreq promiscuousRequest{};
                promiscuousRequest.mr_ifindex = static_cast<int>(interfaceIndex);
                promiscuousRequest.mr_type    = PACKET_MR_PROMISC;
                if (setsockopt(rawFd, SOL_PACKET, PACKET_ADD_MEMBERSHIP, &promiscuousRequest, sizeof(promiscuousRequest)) == 0) {
                    enabledNames.emplace_back(entry->ifa_name);
                }
            }
            freeifaddrs(interfaceList);
        }

        if (enabledNames.empty()) {
            boundInterfaceSummary_ = "any";
        } else {
            std::ostringstream joined;
            for (size_t index = 0; index < enabledNames.size(); ++index) {
                if (index > 0) joined << ",";
                joined << enabledNames[index];
            }
            boundInterfaceSummary_ = joined.str();
        }
    }

    rawBatchBuffer_.resize(kMaxBatchSize * kRawFrameSlotBytes);
    socketHandle_ = static_cast<intptr_t>(rawFd);
    return true;
#else
    (void)interfaceName;
    outErrorMessage = "L2 raw capture is not supported on this platform";
    return false;
#endif
}

bool RawEthernetSocket::setReceiveTimeoutMs(uint32_t timeoutMs) {
    receiveTimeoutMs_ = std::max<uint32_t>(1, timeoutMs);
    if (!isOpen()) return false;
#ifdef _WIN32
    return true;
#elif defined(__linux__)
    timeval timeoutValue{};
    timeoutValue.tv_sec  = static_cast<time_t>(timeoutMs / 1000);
    timeoutValue.tv_usec = static_cast<suseconds_t>((timeoutMs % 1000) * 1000);
    return setsockopt(static_cast<NativeSocket>(socketHandle_), SOL_SOCKET, SO_RCVTIMEO,
                      &timeoutValue, sizeof(timeoutValue)) == 0;
#else
    return false;
#endif
}

size_t RawEthernetSocket::receiveUdpPayloadBatch(RawUdpFrame* outFrames, size_t maxFrames) {
    if (!isOpen() || !outFrames || maxFrames == 0) return 0;
#ifdef _WIN32
    if (!winPcap_ || winPcap_->adapters.empty()) return 0;
    const NpcapApi& api   = getNpcapApi();
    const size_t limit    = std::min(maxFrames, kMaxBatchSize);
    const ULONGLONG start = GetTickCount64();

    size_t validCount = 0;
    while (validCount < limit) {
        for (size_t idx = 0; idx < winPcap_->adapters.size() && validCount < limit; ++idx) {
            auto& adapter = winPcap_->adapters[idx];
            PcapPkthdr*    header = nullptr;
            const uint8_t* data   = nullptr;
            while (validCount < limit) {
                const int rc = api.next_ex(adapter.handle, &header, &data);
                if (rc != 1 || !header || !data) break;
                if (adapter.hasSourceMac && header->caplen >= 12 &&
                    std::memcmp(data + 6, adapter.sourceMac, 6) == 0) {
                    continue;
                }
                if (parseEthernetUdpFrame(
                        data, header->caplen, targetUdpPort_,
                        static_cast<uint32_t>(idx + 1), outFrames[validCount]
                    )) {
                    ++validCount;
                }
            }
        }
        if (validCount > 0) return validCount;
        if ((GetTickCount64() - start) >= receiveTimeoutMs_) return 0;
        Sleep(1);
    }
    return validCount;
#elif defined(__linux__)
    const size_t batchLimit = std::min(maxFrames, kMaxBatchSize);
    std::array<mmsghdr, kMaxBatchSize>     messages{};
    std::array<iovec, kMaxBatchSize>       ioVectors{};
    std::array<sockaddr_ll, kMaxBatchSize> senderAddresses{};

    for (size_t index = 0; index < batchLimit; ++index) {
        ioVectors[index].iov_base = rawBatchBuffer_.data() + (index * kRawFrameSlotBytes);
        ioVectors[index].iov_len  = kRawFrameSlotBytes;

        messages[index].msg_hdr.msg_iov        = &ioVectors[index];
        messages[index].msg_hdr.msg_iovlen     = 1;
        messages[index].msg_hdr.msg_name       = &senderAddresses[index];
        messages[index].msg_hdr.msg_namelen    = sizeof(sockaddr_ll);
        messages[index].msg_hdr.msg_control    = nullptr;
        messages[index].msg_hdr.msg_controllen = 0;
        messages[index].msg_hdr.msg_flags      = 0;
    }

    const int receivedCount = ::recvmmsg(
        static_cast<NativeSocket>(socketHandle_),
        messages.data(),
        static_cast<unsigned int>(batchLimit),
        MSG_WAITFORONE,
        nullptr
    );
    if (receivedCount <= 0) return 0;

    size_t validCount = 0;
    for (int index = 0; index < receivedCount; ++index) {
        if (senderAddresses[index].sll_pkttype == PACKET_OUTGOING) continue;
        const uint8_t* frameBytes = rawBatchBuffer_.data() + (static_cast<size_t>(index) * kRawFrameSlotBytes);
        if (parseEthernetUdpFrame(
                frameBytes, messages[index].msg_len, targetUdpPort_,
                static_cast<uint32_t>(senderAddresses[index].sll_ifindex), outFrames[validCount]
            )) {
            ++validCount;
        }
    }

    return validCount;
#else
    return 0;
#endif
}

bool RawEthernetSocket::sendUdpFrame(
    uint32_t           interfaceIndex,
    const std::string& destinationMac,
    const std::string& destinationIp,
    uint16_t           sourcePort,
    uint16_t           destinationPort,
    const uint8_t*     payloadData,
    size_t             payloadLength
) {
    if (!isOpen() || interfaceIndex == 0 || !payloadData || payloadLength == 0) return false;
#ifdef _WIN32
    if (!winPcap_ || interfaceIndex > winPcap_->adapters.size()) return false;
    const auto& adapter = winPcap_->adapters[interfaceIndex - 1];
    if (!adapter.handle || !adapter.hasSourceMac) return false;

    std::array<uint8_t, 1514> frame{};
    uint8_t targetMacBytes[6]{};
    const size_t totalFrameBytes = buildEthernetUdpFrame(
        adapter.sourceMac, adapter.sourceIpv4, destinationMac, destinationIp,
        sourcePort, destinationPort, payloadData, payloadLength, frame, targetMacBytes
    );
    if (totalFrameBytes == 0) return false;

    const NpcapApi& api = getNpcapApi();
    return api.sendpacket(adapter.handle, frame.data(), static_cast<int>(totalFrameBytes)) == 0;
#elif defined(__linux__)
    uint8_t sourceMacBytes[6]{};
    uint8_t sourceIpv4Bytes[4]{};
    if (!queryInterfaceMacAndIpv4(interfaceIndex, sourceMacBytes, sourceIpv4Bytes)) return false;

    std::array<uint8_t, 1514> frame{};
    uint8_t targetMacBytes[6]{};
    const size_t totalFrameBytes = buildEthernetUdpFrame(
        sourceMacBytes, sourceIpv4Bytes, destinationMac, destinationIp,
        sourcePort, destinationPort, payloadData, payloadLength, frame, targetMacBytes
    );
    if (totalFrameBytes == 0) return false;

    sockaddr_ll targetLinkAddress{};
    targetLinkAddress.sll_family  = AF_PACKET;
    targetLinkAddress.sll_ifindex = static_cast<int>(interfaceIndex);
    targetLinkAddress.sll_halen   = 6;
    std::memcpy(targetLinkAddress.sll_addr, targetMacBytes, 6);

    const ssize_t bytesSent = ::sendto(
        static_cast<NativeSocket>(socketHandle_),
        frame.data(), totalFrameBytes, 0,
        reinterpret_cast<const sockaddr*>(&targetLinkAddress), sizeof(targetLinkAddress)
    );
    return bytesSent == static_cast<ssize_t>(totalFrameBytes);
#else
    (void)destinationMac; (void)destinationIp; (void)sourcePort; (void)destinationPort;
    return false;
#endif
}

void RawEthernetSocket::closeSocket() {
    if (!isOpen()) return;
#ifdef _WIN32
    if (winPcap_) {
        const NpcapApi& api = getNpcapApi();
        for (auto& adapter : winPcap_->adapters) {
            if (adapter.handle && api.close) api.close(adapter.handle);
        }
        winPcap_.reset();
    }
#else
    ::close(static_cast<NativeSocket>(socketHandle_));
#endif
    socketHandle_ = kInvalidSocketHandle;
}

bool RawEthernetSocket::isOpen() const {
    return socketHandle_ != kInvalidSocketHandle;
}

std::string resolveMacAddressFromArpCache(const std::string& ipv4Address) {
#ifdef _WIN32
    // Passive neighbor-table read only (never calls SendARP so ARP-less FPGAs never stall RX)
    if (ipv4Address.rfind("127.", 0) == 0) return "00:00:00:00:00:00";
    IN_ADDR targetAddr{};
    if (inet_pton(AF_INET, ipv4Address.c_str(), &targetAddr) != 1) return "00:00:00:00:00:00";

    ULONG tableSize = 0;
    if (GetIpNetTable(nullptr, &tableSize, FALSE) != ERROR_INSUFFICIENT_BUFFER || tableSize == 0) {
        return "00:00:00:00:00:00";
    }
    std::vector<uint8_t> buffer(tableSize);
    auto* netTable = reinterpret_cast<MIB_IPNETTABLE*>(buffer.data());
    if (GetIpNetTable(netTable, &tableSize, FALSE) == NO_ERROR) {
        for (DWORD i = 0; i < netTable->dwNumEntries; ++i) {
            const MIB_IPNETROW& row = netTable->table[i];
            if (row.dwAddr == targetAddr.S_un.S_addr &&
                row.dwPhysAddrLen == 6 &&
                row.dwType != MIB_IPNET_TYPE_INVALID) {
                const uint64_t packed = packMacBytes(row.bPhysAddr);
                if (packed != 0) return formatMacFromPacked(packed);
            }
        }
    }
    return "00:00:00:00:00:00";
#else
    std::ifstream arpFile("/proc/net/arp");
    if (!arpFile.is_open()) return "00:00:00:00:00:00";
    std::string headerLine;
    std::getline(arpFile, headerLine);

    std::string line;
    while (std::getline(arpFile, line)) {
        std::istringstream columns(line);
        std::string entryIp, hardwareType, flags, entryMac;
        if (columns >> entryIp >> hardwareType >> flags >> entryMac) {
            if (entryIp == ipv4Address) return entryMac;
        }
    }
    return "00:00:00:00:00:00";
#endif
}

int64_t currentEpochMilliseconds() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

}
