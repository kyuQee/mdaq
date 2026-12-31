find_package(Threads REQUIRED)

add_library(mdaq_core STATIC
    include/mdaq/Types.hpp
    include/mdaq/PacketCodec.hpp
    include/mdaq/PacketCaptureRing.hpp
    include/mdaq/ConfigLoader.hpp
    include/mdaq/PlatformSocket.hpp
    include/mdaq/DaqRegistry.hpp
    include/mdaq/DaqEngine.hpp
    src/PacketCodec.cpp
    src/ConfigLoader.cpp
    src/PlatformSocket.cpp
    src/DaqRegistry.cpp
    src/DaqEngine.cpp
)

target_include_directories(mdaq_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(mdaq_core PUBLIC Threads::Threads)

if(WIN32)
    target_link_libraries(mdaq_core PUBLIC ws2_32 iphlpapi)
    target_compile_definitions(mdaq_core PUBLIC _WIN32_WINNT=0x0A00 NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
