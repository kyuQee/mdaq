# mdaq

[![CI](https://github.com/kyuQee/mdaq/actions/workflows/ci.yml/badge.svg)](https://github.com/kyuQee/mdaq/actions/workflows/ci.yml)
[![Release](https://github.com/kyuQee/mdaq/actions/workflows/release.yml/badge.svg)](https://github.com/kyuQee/mdaq/releases/tag/rolling)

Channel-wise Ethernet DAQ telemetry monitor, raw packet inspector, and FPGA UDP command controller written in C++20 with an optional Qt6 QML GUI.

## Downloads

Pre-built **rolling releases** for Linux and Windows (x64) are published on the [rolling release page](https://github.com/kyuQee/mdaq/releases/tag/rolling):

- `mdaq-linux-x64.tar.gz` — Linux CLI + Qt6 GUI
- `mdaq-linux-cli-x64.tar.gz` — Linux standalone CLI (no Qt)
- `mdaq-windows-x64.msi` — Windows x64 installer (CLI + Qt6 GUI, shortcuts, adds `mdaq` to `PATH`; unsigned)
- `mdaq-windows-x64.zip` — Windows x64 portable CLI + Qt6 GUI (bundled Qt + MSVC CRT)
- `mdaq-windows-cli-x64.zip` — Windows x64 standalone CLI (no Qt)
- `SHA256SUMS.txt` — SHA-256 checksums

## Building

### Linux (Ubuntu / Debian)

```bash
sudo apt-get update
sudo apt-get install -y cmake ninja-build libgl1-mesa-dev libxkbcommon-dev qt6-base-dev qt6-declarative-dev

# Full (CLI + GUI)
cmake --preset linux-full-release
cmake --build --preset linux-full-release

# CLI only (no Qt)
cmake --preset linux-cli-release
cmake --build --preset linux-cli-release

# Optional: enable AF_PACKET kernel bypass without running as root
sudo setcap cap_net_raw+ep build/linux-full-release/bin/mdaq_gui build/linux-full-release/bin/mdaq
