# JUCE-free modulation-chain smoke test
From the repository root, with GCC on Linux:

```sh
g++ -std=c++23 -O1 -ffunction-sections -fdata-sections -Isrc \
  tests/modulation_chain_native/main.cpp src/core/Song.cpp src/core/MidiGenerate.cpp \
  -Wl,--gc-sections -o modchain-smoke
./modchain-smoke
```

This checks waveform blending, legacy waveform defaults, speed factors,
supported controls and deterministic ordering for acyclic/cyclic chains.
The full renderer, routing, FL export and removal regression cases are in
`tests/ModChainTests.inc` and run with the normal `lynx_tests` executable.
