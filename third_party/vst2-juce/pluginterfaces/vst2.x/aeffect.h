// STYM2149 — VST 2.4 interface for JUCE's VST2 wrapper, core part (D-679)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// JUCE 8's VST2 client (juce_audio_plugin_client_VST2.cpp) includes "pluginterfaces/vst2.x/aeffect.h" and
// "aeffectx.h" inside its namespace Vst2 and uses the historical names of the VST 2.4 interface. Steinberg no longer
// distributes that SDK, so these two headers give those names from free sources only, without any file of the
// Steinberg SDK:
//   - Xaymar's clean-room VST 2.x SDK (third_party/vst2sdk, BSD-3-Clause) for the effect structure, the opcodes, the
//     flags, the events, the pin and speaker structures, the categories and the string lengths; the test
//     tests/unit/test_vst2_abi.cpp checks every such value and structure layout against its vst.h;
//   - the interface's public documentation, as DISTRHO DPF does (DistrhoPluginVST2.cpp, ISC), for what Xaymar's SDK
//     does not describe yet: VstTimeInfo and its flags, the SMPTE frame rates, the speaker types beyond Ls/Rs/Sl/Sr,
//     the speaker arrangements beyond mono, stereo, 4.0, 5.0, 5.1 and 7.1, MidiKeyName and the process precision.
// Where the two disagree, the host's actual behaviour decides; the cases are commented below.
//
// No include here: the file is read inside namespace Vst2, after <cstdint> (juce_core). Same packing as the
// interface (8 bytes), as vst.h does.
#pragma once

#pragma pack(push, 8)

#if defined(_WIN32) || defined(_WIN64)
 #define VSTCALLBACK __cdecl
#else
 #define VSTCALLBACK
#endif

typedef int32_t VstInt32;
typedef int16_t VstInt16;
typedef intptr_t VstIntPtr;

struct AEffect;

// Host callback. Its "value" argument is pointer-sized: Xaymar's vst_host_callback_t declares it int64_t, which is
// wrong in a 32-bit process (the effect's dispatcher, the other direction, has intptr_t there in both).
typedef VstIntPtr(VSTCALLBACK* audioMasterCallback)(AEffect* effect, VstInt32 opcode, VstInt32 index, VstIntPtr value,
                                                     void* ptr, float opt);
typedef VstIntPtr(VSTCALLBACK* AEffectDispatcherProc)(AEffect* effect, VstInt32 opcode, VstInt32 index,
                                                       VstIntPtr value, void* ptr, float opt);
typedef void(VSTCALLBACK* AEffectProcessProc)(AEffect* effect, float** inputs, float** outputs, VstInt32 sampleFrames);
typedef void(VSTCALLBACK* AEffectProcessDoubleProc)(AEffect* effect, double** inputs, double** outputs,
                                                     VstInt32 sampleFrames);
typedef void(VSTCALLBACK* AEffectSetParameterProc)(AEffect* effect, VstInt32 index, float parameter);
typedef float(VSTCALLBACK* AEffectGetParameterProc)(AEffect* effect, VstInt32 index);

// 'VstP' (VST_MAGICNUMBER).
#define kEffectMagic 0x56737450

// vst_effect_t.
struct AEffect {
  VstInt32 magic;
  AEffectDispatcherProc dispatcher;
  AEffectProcessProc process;  // accumulating process of VST 1, unused by the hosts of VST 2.4
  AEffectSetParameterProc setParameter;
  AEffectGetParameterProc getParameter;
  VstInt32 numPrograms;
  VstInt32 numParams;
  VstInt32 numInputs;
  VstInt32 numOutputs;
  VstInt32 flags;
  VstIntPtr resvd1;
  VstIntPtr resvd2;
  VstInt32 initialDelay;
  VstInt32 realQualities;
  VstInt32 offQualities;
  float ioRatio;
  void* object;
  void* user;
  VstInt32 uniqueID;
  VstInt32 version;
  AEffectProcessProc processReplacing;
  AEffectProcessDoubleProc processDoubleReplacing;
  char future[56];
};

// VST_EFFECT_FLAG.
enum VstAEffectFlags {
  effFlagsHasEditor = 1 << 0,
  effFlagsCanReplacing = 1 << 4,
  effFlagsProgramChunks = 1 << 5,
  effFlagsIsSynth = 1 << 8,
  effFlagsNoSoundInStop = 1 << 9,
  effFlagsCanDoubleReplacing = 1 << 12
};

// VST_EFFECT_OPCODE_00 to _35 (the opcodes of VST 1).
enum AEffectOpcodes {
  effOpen = 0x00,
  effClose = 0x01,
  effSetProgram = 0x02,
  effGetProgram = 0x03,
  effSetProgramName = 0x04,
  effGetProgramName = 0x05,
  effGetParamLabel = 0x06,
  effGetParamDisplay = 0x07,
  effGetParamName = 0x08,
  effSetSampleRate = 0x0A,
  effSetBlockSize = 0x0B,
  effMainsChanged = 0x0C,
  effEditGetRect = 0x0D,
  effEditOpen = 0x0E,
  effEditClose = 0x0F,
  effEditIdle = 0x13,
  effIdentify = 0x16,
  effGetChunk = 0x17,
  effSetChunk = 0x18
};

// VST_HOST_OPCODE_00 to _03.
enum AudioMasterOpcodes {
  audioMasterAutomate = 0x00,
  audioMasterVersion = 0x01,
  audioMasterCurrentId = 0x02,
  audioMasterIdle = 0x03
};

// VST_BUFFER_SIZE.
enum VstStringConstants {
  kVstMaxProgNameLen = 24,
  kVstMaxParamStrLen = 8,
  kVstMaxVendorStrLen = 64,
  kVstMaxProductStrLen = 64,
  kVstMaxEffectNameLen = 32
};

// vst_rect_t.
struct ERect {
  VstInt16 top;
  VstInt16 left;
  VstInt16 bottom;
  VstInt16 right;
};

#pragma pack(pop)
