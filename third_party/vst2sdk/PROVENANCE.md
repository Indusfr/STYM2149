Copy of `include/vst.h` of Xaymar's VST 2.x SDK (https://github.com/Xaymar/vst2sdk), commit 339d4f31590bf77c0d0d248e09a380ac6285e069 of 08/08/2025 (SHA-256 of the file 233904ea23b8cc0b16028d37eff1f5a983f840355b7c5389ce1c62bbfbc33e31), BSD-3-Clause (see LICENSE). A clean-room reimplementation of the VST 2.x interface, used by DISTRHO DPF among others; it contains no file of Steinberg's VST2 SDK.

Kept: `include/vst.h` and `LICENSE`, identical to the repository's. Left out: `include/vst.hpp`, `include/cvst`, the documentation and the Doxygen file. No change.

Use (D-679): `tests/unit/test_vst2_abi.cpp` checks against it, at compile time, every value and structure layout of `third_party/vst2-juce`, the headers with the historical names that JUCE's VST2 wrapper includes. It is not compiled into the plugin. Where it differs from what the hosts do (the host callback's `value` argument declared `int64_t`, the layout of `vst_events_t`, the host opcode of the events sent to the host), `third_party/vst2-juce/pluginterfaces/vst2.x/aeffectx.h` says so and follows the hosts.

VST is a trademark of Steinberg Media Technologies GmbH. The SDK grants no right to the trademark.
