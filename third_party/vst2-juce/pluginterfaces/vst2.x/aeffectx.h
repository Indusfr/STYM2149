// STYM2149 — VST 2.4 interface for JUCE's VST2 wrapper, extensions of VST 2.x (D-679)
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// Sources: see aeffect.h. "Xaymar" = third_party/vst2sdk/include/vst.h, checked by tests/unit/test_vst2_abi.cpp;
// "documentation" = the interface's public documentation, the values that Xaymar's SDK leaves numbered or "@todo".
#pragma once

#include "aeffect.h"

#pragma pack(push, 8)

// VST_VERSION_2_4_0_0.
#define kVstVersion 2400

// VST_EFFECT_OPCODE_19 to _4F. Xaymar names most of them; effGetProgramNameIndexed (0x1D), effKeysRequired (0x39),
// effGetCurrentMidiProgram (0x3F), effGetMidiKeyName (0x42), effSetTotalSampleToProcess (0x49),
// effSetProcessPrecision (0x4D) and the MIDI channel counts (0x4E, 0x4F) are numbered there only: their meaning is the
// documentation's.
enum AEffectXOpcodes {
  effProcessEvents = 0x19,
  effCanBeAutomated = 0x1A,
  effString2Parameter = 0x1B,
  effGetProgramNameIndexed = 0x1D,
  effGetInputProperties = 0x21,
  effGetOutputProperties = 0x22,
  effGetPlugCategory = 0x23,
  effSetSpeakerArrangement = 0x2A,
  effSetBypass = 0x2C,
  effGetEffectName = 0x2D,
  effGetVendorString = 0x2F,
  effGetProductString = 0x30,
  effGetVendorVersion = 0x31,
  effVendorSpecific = 0x32,
  effCanDo = 0x33,
  effGetTailSize = 0x34,
  effIdle = 0x35,
  effGetParameterProperties = 0x38,
  effKeysRequired = 0x39,
  effGetVstVersion = 0x3A,
  effEditKeyDown = 0x3B,
  effEditKeyUp = 0x3C,
  effGetMidiProgramName = 0x3E,
  effGetCurrentMidiProgram = 0x3F,
  effGetMidiProgramCategory = 0x40,
  effHasMidiProgramsChanged = 0x41,
  effGetMidiKeyName = 0x42,
  effBeginSetProgram = 0x43,
  effEndSetProgram = 0x44,
  effGetSpeakerArrangement = 0x45,
  effShellGetNextPlugin = 0x46,
  effStartProcess = 0x47,
  effStopProcess = 0x48,
  effSetTotalSampleToProcess = 0x49,
  effBeginLoadBank = 0x4B,
  effBeginLoadProgram = 0x4C,
  effSetProcessPrecision = 0x4D,
  effGetNumMidiInputChannels = 0x4E,
  effGetNumMidiOutputChannels = 0x4F
};

// VST_HOST_OPCODE_06 to _2C. audioMasterWantMidi (0x06), audioMasterGetTime (0x07) and audioMasterProcessEvents
// (0x08) are numbered only in Xaymar's SDK, which describes "send events to the host" at 0x09
// (VST_HOST_OPCODE_EVENT): the hosts take them at 0x08, as DPF sends them (DistrhoPluginVST2.cpp). STYM2149 sends no
// MIDI to the host (NEEDS_MIDI_OUTPUT FALSE), so JUCE never calls it.
enum AudioMasterOpcodesX {
  audioMasterWantMidi = 0x06,
  audioMasterGetTime = 0x07,
  audioMasterProcessEvents = 0x08,
  audioMasterIOChanged = 0x0D,
  audioMasterSizeWindow = 0x0F,
  audioMasterGetSampleRate = 0x10,
  audioMasterGetBlockSize = 0x11,
  audioMasterGetInputLatency = 0x12,
  audioMasterGetOutputLatency = 0x13,
  audioMasterGetCurrentProcessLevel = 0x17,
  audioMasterGetVendorString = 0x20,
  audioMasterGetProductString = 0x21,
  audioMasterGetVendorVersion = 0x22,
  audioMasterVendorSpecific = 0x23,
  audioMasterCanDo = 0x25,
  audioMasterGetLanguage = 0x26,
  audioMasterGetDirectory = 0x29,
  audioMasterUpdateDisplay = 0x2A,
  audioMasterBeginEdit = 0x2B,
  audioMasterEndEdit = 0x2C
};

// VST_HOST_ACTIVE_THREAD, answer of audioMasterGetCurrentProcessLevel.
enum VstProcessLevels {
  kVstProcessLevelUnknown = 0,
  kVstProcessLevelUser = 1,
  kVstProcessLevelRealtime = 2,
  kVstProcessLevelPrefetch = 3,
  kVstProcessLevelOffline = 4
};

// VST_BUFFER_SIZE.
enum Vst2StringConstants {
  kVstMaxNameLen = 64,
  kVstMaxLabelLen = 64,
  kVstMaxShortLabelLen = 8,
  kVstMaxCategLabelLen = 24
};

// Events: vst_event_t, VST_EVENT_TYPE_MIDI and _MIDI_SYSEX.
enum VstEventTypes { kVstMidiType = 1, kVstSysExType = 6 };

struct VstEvent {
  VstInt32 type;
  VstInt32 byteSize;
  VstInt32 deltaFrames;
  VstInt32 flags;
  char data[16];
};

// Not vst_events_t, which has a 32-bit reserved field and a pointer to the array of events: in the interface the
// reserved field is pointer-sized and the array follows it in the structure itself, as JUCE writes it
// (juce_VSTMidiEventList.h) and DPF reads it (HostVstEvents, "void* reserved").
struct VstEvents {
  VstInt32 numEvents;
  VstIntPtr reserved;
  VstEvent* events[2];
};

// vst_event_midi_t: is_real_time, length, offset, data, tune, velocity.
struct VstMidiEvent {
  VstInt32 type;
  VstInt32 byteSize;
  VstInt32 deltaFrames;
  VstInt32 flags;
  VstInt32 noteLength;
  VstInt32 noteOffset;
  char midiData[4];
  char detune;
  char noteOffVelocity;
  char reserved1;
  char reserved2;
};

enum VstMidiEventFlags { kVstMidiEventIsRealtime = 1 << 0 };

// vst_event_midi_sysex_t: size, data.
struct VstMidiSysexEvent {
  VstInt32 type;
  VstInt32 byteSize;
  VstInt32 deltaFrames;
  VstInt32 flags;
  VstInt32 dumpBytes;
  VstIntPtr resvd1;
  char* sysexDump;
  VstIntPtr resvd2;
};

// Transport and time (documentation; DPF's VstTimeInfo has the same fields).
struct VstTimeInfo {
  double samplePos;
  double sampleRate;
  double nanoSeconds;
  double ppqPos;
  double tempo;
  double barStartPos;
  double cycleStartPos;
  double cycleEndPos;
  VstInt32 timeSigNumerator;
  VstInt32 timeSigDenominator;
  VstInt32 smpteOffset;
  VstInt32 smpteFrameRate;
  VstInt32 samplesToNextClock;
  VstInt32 flags;
};

enum VstTimeInfoFlags {
  kVstTransportChanged = 1,
  kVstTransportPlaying = 1 << 1,
  kVstTransportCycleActive = 1 << 2,
  kVstTransportRecording = 1 << 3,
  kVstAutomationWriting = 1 << 6,
  kVstAutomationReading = 1 << 7,
  kVstNanosValid = 1 << 8,
  kVstPpqPosValid = 1 << 9,
  kVstTempoValid = 1 << 10,
  kVstBarsValid = 1 << 11,
  kVstCyclePosValid = 1 << 12,
  kVstTimeSigValid = 1 << 13,
  kVstSmpteValid = 1 << 14,
  kVstClockValid = 1 << 15
};

enum VstSmpteFrameRate {
  kVstSmpte24fps = 0,
  kVstSmpte25fps = 1,
  kVstSmpte2997fps = 2,
  kVstSmpte30fps = 3,
  kVstSmpte2997dfps = 4,
  kVstSmpte30dfps = 5,
  kVstSmpteFilm16mm = 6,
  kVstSmpteFilm35mm = 7,
  kVstSmpte239fps = 10,
  kVstSmpte249fps = 11,
  kVstSmpte599fps = 12,
  kVstSmpte60fps = 13
};

// VST_EFFECT_CATEGORY.
enum VstPlugCategory {
  kPlugCategUnknown = 0,
  kPlugCategEffect = 1,
  kPlugCategSynth = 2,
  kPlugCategAnalysis = 3,
  kPlugCategMastering = 4,
  kPlugCategSpacializer = 5,
  kPlugCategRoomFx = 6,
  kPlugSurroundFx = 7,
  kPlugCategRestoration = 8,
  kPlugCategOfflineProcess = 9,
  kPlugCategShell = 10,
  kPlugCategGenerator = 11,
  kPlugCategMaxCount
};

// vst_stream_properties_t and VST_STREAM_FLAG (bit 0, unnamed there, is "active" in the documentation).
struct VstPinProperties {
  char label[kVstMaxLabelLen];
  VstInt32 flags;
  VstInt32 arrangementType;
  char shortLabel[kVstMaxShortLabelLen];
  char future[48];
};

enum VstPinPropertiesFlags { kVstPinIsActive = 1 << 0, kVstPinIsStereo = 1 << 1, kVstPinUseSpeaker = 1 << 2 };

// vst_speaker_properties_t: azimuth, altitude, distance, name, type.
struct VstSpeakerProperties {
  float azimuth;
  float elevation;
  float radius;
  float reserved;
  char name[kVstMaxNameLen];
  VstInt32 type;
  char future[28];
};

// vst_speaker_arrangement_t declares 32 speakers; the interface declares 8 and the host allocates more (JUCE's
// VstSpeakerConfigurationHolder allocates sizeof (VstSpeakerArrangement) plus the speakers beyond the 8th).
struct VstSpeakerArrangement {
  VstInt32 type;
  VstInt32 numChannels;
  VstSpeakerProperties speakers[8];
};

// VST_SPEAKER_TYPE names M, L, R, C, Lfe, Ls, Rs, Sl and Sr; the others are the documentation's.
enum VstSpeakerType {
  kSpeakerUndefined = 0x7fffffff,
  kSpeakerM = 0,
  kSpeakerL = 1,
  kSpeakerR = 2,
  kSpeakerC = 3,
  kSpeakerLfe = 4,
  kSpeakerLs = 5,
  kSpeakerRs = 6,
  kSpeakerLc = 7,
  kSpeakerRc = 8,
  kSpeakerS = 9,
  kSpeakerCs = kSpeakerS,
  kSpeakerSl = 10,
  kSpeakerSr = 11,
  kSpeakerTm = 12,
  kSpeakerTfl = 13,
  kSpeakerTfc = 14,
  kSpeakerTfr = 15,
  kSpeakerTrl = 16,
  kSpeakerTrc = 17,
  kSpeakerTrr = 18,
  kSpeakerLfe2 = 19
};

// VST_SPEAKER_ARRANGEMENT_TYPE names custom, unknown, mono, stereo, 4.0, 5.0, 5.1 and 7.1; the others are the
// documentation's.
enum VstSpeakerArrangementType {
  kSpeakerArrUserDefined = -2,
  kSpeakerArrEmpty = -1,
  kSpeakerArrMono = 0,
  kSpeakerArrStereo = 1,
  kSpeakerArrStereoSurround = 2,
  kSpeakerArrStereoCenter = 3,
  kSpeakerArrStereoSide = 4,
  kSpeakerArrStereoCLfe = 5,
  kSpeakerArr30Cine = 6,
  kSpeakerArr30Music = 7,
  kSpeakerArr31Cine = 8,
  kSpeakerArr31Music = 9,
  kSpeakerArr40Cine = 10,
  kSpeakerArr40Music = 11,
  kSpeakerArr41Cine = 12,
  kSpeakerArr41Music = 13,
  kSpeakerArr50 = 14,
  kSpeakerArr51 = 15,
  kSpeakerArr60Cine = 16,
  kSpeakerArr60Music = 17,
  kSpeakerArr61Cine = 18,
  kSpeakerArr61Music = 19,
  kSpeakerArr70Cine = 20,
  kSpeakerArr70Music = 21,
  kSpeakerArr71Cine = 22,
  kSpeakerArr71Music = 23,
  kSpeakerArr80Cine = 24,
  kSpeakerArr80Music = 25,
  kSpeakerArr81Cine = 26,
  kSpeakerArr81Music = 27,
  kSpeakerArr102 = 28,
  kNumSpeakerArr
};

enum VstProcessPrecision { kVstProcessPrecision32 = 0, kVstProcessPrecision64 = 1 };

// Answer of effGetMidiKeyName (documentation).
struct MidiKeyName {
  VstInt32 thisProgramIndex;
  VstInt32 thisKeyNumber;
  char keyName[kVstMaxNameLen];
  VstInt32 reserved;
  VstInt32 flags;
};

#pragma pack(pop)
