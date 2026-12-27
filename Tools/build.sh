#!/bin/zsh
# C++を直したあとのビルド
cd "$(dirname "$0")/.."
"/Users/Shared/Epic Games/UE_5.9/Engine/Build/BatchFiles/Mac/Build.sh" CitySmashEditor Mac Development -Project="$PWD/CitySmash.uproject" -WaitMutex
