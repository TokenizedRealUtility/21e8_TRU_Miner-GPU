#!/usr/bin/env bash
set -euo pipefail
sudo apt-get update
sudo apt-get install -y build-essential cmake pkg-config ocl-icd-opencl-dev opencl-headers libssl-dev libcurl4-openssl-dev nlohmann-json3-dev clinfo
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
echo
echo "Built: $PWD/build/bin/21e8_TRU_Miner"
echo "Run:   ./build/bin/21e8_TRU_Miner --list-devices"
echo "Then:  ./build/bin/21e8_TRU_Miner --self-test"
