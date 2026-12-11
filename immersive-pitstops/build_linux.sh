#!/bin/sh
# 1.1.11: builds bin/immersive-pitstops-helper, the Pit Stops page's Linux helper, on Linux or in WSL's Ubuntu. From
# Windows, in the immersive-pitstops folder:   wsl -d Ubuntu -u root -- sh build_linux.sh
# A static program (no libraries needed on the player's PC). The DLL is the same on Linux (the game runs under Proton).
set -e
cd "$(dirname "$0")"
command -v g++ >/dev/null || { apt-get update; DEBIAN_FRONTEND=noninteractive apt-get install -y build-essential; }
mkdir -p bin
g++ -std=c++2c -O2 -static -s -Wall -Wno-unused -Inative/include helper/src/main.cpp -o bin/immersive-pitstops-helper
echo "built bin/immersive-pitstops-helper"
