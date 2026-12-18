#!/bin/bash
# Fantomine (NINE HANDS | DSP) - compilation locale macOS (binaire universel Apple Silicon + Intel)
# Prerequis : Xcode (ou "xcode-select --install") et CMake (brew install cmake).
# Lancer :  bash build_macos.sh
set -e
cd "$(dirname "$0")"
JUCEOPT=""
[ -f JUCE/CMakeLists.txt ] && JUCEOPT="-DJUCE_LOCAL_PATH=$PWD/JUCE"
[ -f ../JUCE/CMakeLists.txt ] && JUCEOPT="-DJUCE_LOCAL_PATH=$(cd ..; pwd)/JUCE"
cmake -S . -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" $JUCEOPT
cmake --build build --config Release -- -quiet
OUT=build/Fantomine_artefacts/Release/VST3/Fantomine.vst3
rm -rf VST3/Fantomine.vst3 && mkdir -p VST3 && cp -R "$OUT" VST3/
mkdir -p ~/Library/Audio/Plug-Ins/VST3
rm -rf ~/Library/Audio/Plug-Ins/VST3/Fantomine.vst3
cp -R "$OUT" ~/Library/Audio/Plug-Ins/VST3/
echo "Installe dans ~/Library/Audio/Plug-Ins/VST3/Fantomine.vst3 (Reaper : Re-scan des plugins)"
