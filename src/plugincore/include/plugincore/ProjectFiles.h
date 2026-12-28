// STYM2149 — plugincore: binary files of the File menu (preset, pattern, Song, kit) and the naming rules of the
// Patches library
// Programming: Pascal 'Indus' Nowak (with Claude's help).
// Copyright © 2026 Indus / PRISM. Licence : AGPLv3 (voir LICENSE).
//
// File > Load, Save and Save as write and read the format of the plugin state (State.h), described in
// docs/FILE_FORMAT.md. The JSON files of the prototype (preset, pattern, Song, kit) are no longer written nor read:
// STYM2149 has not been released, so no user keeps one (Indus, 29/10/2026 14:20). The Patches library stays in
// JSON (Patches.h): its file is shared by every project, and the Patches window imports and exports it; its "stym" key
// = {v: 1} says which version of the STYM2149 additions it carries, a more recent one being reported when
// reading, which takes what it knows.
#pragma once
#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugincore/Json.h"
#include "plugincore/Parameters.h"
#include "plugincore/State.h"
#include "ymengine/DrumKit.h"
#include "ymseq/Project.h"

namespace stym::plugin {

// The files of the File menu, and the Patches library (Patches.h).
// Project (the prototype's preset), Pattern, Song and Kit were the prototype's JSON files; they now name the binary
// formats below (nativeExtension). Preset: the sounds, the banks and the settings, without the music.
enum class FileKind : uint8_t { Project, Pattern, Song, Kit, Patches, Preset };
inline constexpr int kFileKinds = 6;

// Version of the STYM2149 additions in the JSON of the Patches library ("stym" key).
inline constexpr int kStymFileVersion = 1;
// "stym" key = {v: kStymFileVersion} appended at the end of the document.
void markStymFile(json::Value& doc);
// Document whose "stym" key comes from a more recent version of STYM2149.
bool newerStymFile(const json::Value& doc) noexcept;

// Name offered by the Export of the Patches library (the prototype's, without PRISM).
inline constexpr std::string_view kPatchLibraryFileName = "stym2149-patches.json";
// ensureJson: edge spaces removed, ".json" appended if missing (case ignored); empty if the name is empty.
std::string ensureJson(std::string_view name);
// Same rule for the exports: the first extension (in lower case) appended if the name ends with none of them.
std::string ensureExtension(std::string_view name, std::initializer_list<std::string_view> extensions);

// A Song file read (NativeRead), applied by applySongFile.
// songFile is the prototype's name for its Song file reader.
struct SongFile {
    // Every Song of the file (Indus 26/11/2026 16:01, choice D, all the subsongs and the pattern bank), `current`
    // the one played and edited.
    std::vector<ymseq::Song> songs = std::vector<ymseq::Song>(1);
    int current = 0;
    bool songOn = false;  // the Song mode switch of the file
    // Its tags (title, composer...), those of the project that wrote it; none in a file written before.
    TuneTags tags;
    bool hasTags = false;
    bool hasPatterns = false;  // it replaces the patterns (ymseq::kPatterns: 256, 32 before)
    std::vector<std::optional<ymseq::Pattern>> patterns =
        std::vector<std::optional<ymseq::Pattern>>(size_t(ymseq::kPatterns));  // nullopt: no pattern (heap)
    std::vector<ymengine::TrackFx> stepFx;     // effects of their FX and SND cells
    std::vector<ymseq::PitchSlot> pitchBank;   // pitch tables of their Mxx
    std::vector<ymengine::FxParams> stepMaster;  // master effects of the FX cells
};
// Reader of songFile of the prototype: every Song and Song on replaced; patterns replaced if the file has
// some, the current pattern staying the one with the same number (empty, of the current length, if the file lacks it).
void applySongFile(const SongFile& f, ymseq::Project& p, bool& songOn);

// Binary files of File > Load, Save and Save as: the format of the plugin state (State.h), described field by
// field in docs/FILE_FORMAT.md, the flags of the header giving the kind of file. Project (.stym): the whole state
// without the recorder take; pattern (.stympat): the current pattern, as pattern 0; Song (.stymsng): Song flag,
// patterns created, every Song with its name and its curves, the project's tags; kit (.stymkit): the Chipdrum kit.
std::string_view nativeExtension(FileKind k) noexcept;
// Name offered by the first Save: "stym2149.stym", "stym2149.stympat"...
std::string nativeFileName(FileKind k);
// preset: what a Preset file adds, ignored for the other kinds.
// `length`: a project's or a Song's, as measured for the Players; the other kinds go without.
std::vector<uint8_t> encodeNativeFile(FileKind k, const ParamValues& values, const NonParamState& extras,
                                      const PresetExtras& preset = {}, const ProjectLength* length = nullptr);
// A Preset file put in place: the values and the extras of the file, the music of `now` kept (the patterns,
// the Songs and their curves, the Session, the tags, the view, the export target, the sequencer's tempo, timing, swing,
// loop and Song mode).
void applyPreset(const NonParamState& now, NonParamState& file);
// Content that starts with the header of the format ("STYM").
bool isNativeFile(std::string_view bytes) noexcept;
// A binary file read: its kind and what it carries for that kind.
struct NativeRead {
    bool ok = false;  // false: not a readable file (nothing to apply)
    bool newer = false;       // refused: written by a more recent version of STYM2149
    FileKind kind = FileKind::Project;
    ParamValues values{};     // project
    NonParamState extras;     // project
    ymseq::Pattern pattern;   // pattern
    std::vector<ymengine::TrackFx> stepFx;  // pattern: effects of its FX and SND cells (ymseq::adoptStepFx)
    std::vector<ymseq::PitchSlot> pitchBank;  // pattern: pitch tables of its Mxx
    std::vector<ymengine::FxParams> stepMaster;  // pattern: master effects of its FX cells
    SongFile song;            // Song, applied by applySongFile
    ymengine::KitParams kit;  // kit
    PresetExtras preset;      // preset (with values and extras)
    std::optional<ProjectLength> length;  // project or Song: one pass, measured when it was saved
};
// A length read from a file still right for `values` (review): measured at the same replay tick. A Song file
// is played over the current project's parameters.
bool lengthFits(const ProjectLength& l, const ParamValues& values) noexcept;
// Parses a file read from disk; allocates. Message thread (File > Load) or tests. Prefer readNativeFileOnHeap in the
// editor.
NativeRead readNativeFile(std::string_view bytes);
// The same on the heap (a whole project, over 200 KB): what the editor and the plugin use.
std::unique_ptr<NativeRead> readNativeFileOnHeap(std::string_view bytes);

}  // namespace stym::plugin
