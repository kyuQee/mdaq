add_executable(mdaq
    src/main.cpp
)

target_link_libraries(mdaq PRIVATE mdaq_core)

if(UNIX AND NOT APPLE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_link_options(mdaq PRIVATE -static-libstdc++ -static-libgcc)
endif()
