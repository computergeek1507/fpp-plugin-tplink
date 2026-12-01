#!/bin/bash
# Builds the light colour tests on any Linux/macOS box (no FPP needed) and runs them.
set -e
cd "$(dirname "$0")"
c++ -std=c++17 -Wall -Wextra -O1 -Istubs -I../src -o light_color_tests light_color_tests.cpp \
    ../src/TPLinkLight.cpp ../src/BaseLight.cpp ../src/BaseItem.cpp \
    ../src/core/KasaProtocol.cpp ../src/core/MiniJson.cpp -lpthread
./light_color_tests
