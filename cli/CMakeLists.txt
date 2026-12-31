add_executable(mdaq
    src/main.cpp
)

target_link_libraries(mdaq PRIVATE mdaq_core)
