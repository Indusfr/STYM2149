# STYM2149 architecture

Programming: Pascal 'Indus' Nowak (with Claude's help) — Copyright © 2026 Indus / PRISM. Licence: AGPLv3.

This guide is for developers who take over or contribute to STYM2149. It describes the code as it is in the
repository; every statement points to the file that backs it. Items still open are marked **TO CONFIRM**.

Conventions you will meet everywhere:

- Source comments are in English; thresholds `S1` to `S11` are the fidelity thresholds of the emulation.
- Comments often cite `STYM2149_SPEC.md` (the specification) and `YM2149_Prototype.html` (the JavaScript
  prototype the product reproduces). Neither file is versioned in this repository.
- The tests (`tests/`) and the development tools (`tools/`, except `tools/replay`) are kept in the development
  repository and are not published here; where this guide or a source comment names one of their files, it names
  a file of that repository.
- Namespaces: `stym::ymcore`, `stym::ymengine`, `stym::ymseq`, `stym::ymio`, `stym::plugin` (plugincore and the
  JUCE glue), `stym::gemui`, `stym::pluginui`.

## 1. Overview and layering

STYM2149 is a stack of static libraries. Only `src/plugin` includes JUCE; every other module is plain C++20
(no `juce` reference anywhere under `src/ymcore`, `src/ymengine`, `src/ymseq`, `src/ymio`, `src/plugincore`,
`src/gemui`, `src/pluginui`). This is what lets the tools and most tests run without JUCE.

| Module (CMake target) | Responsibility | Key files |
|---|---|---|
| `src/ymcore` (`ymcore`) | YM2149F model at clk/8 (250 kHz at 2 MHz), ported from AtariAudio 1.26; measured 32×32×32 mixing table (DAC); timestamped register writes; chip → host rate (`OutputMode::Raw` Kaiser sinc, `RawBox` AtariAudio averaging, `Retro` last internal step); DC removal; ST/STE board filters | `Ym2149.h`, `ChipRenderer.h`, `SincResampler.h`, `RegisterQueue.h`, `BoardFilters.h`, `TickStreamOutput.h`, `ChipConfig.h` |
| `src/ymengine` (`ymengine`) | Voice engine: 32 lane + 160 chord + 16 pool voices, 208 in all (`Engine::kVoices`, `Engine.h`; 32 tracks); modes `Studio16` and `Studio32` (16 or 32 virtual channels, stereo; `studioMode`, `studioTracks`), `Authentic3` and `Dual3` (real chips, mono like the ST; stereo with the STE DMA sound); MFP 68901 timers; generators Chip, SID, Digidrum, Sync Buzzer, Chipdrum, DMA (STE); ADSR, vibrato, LFO, arpeggio, slides; echo of the notes (repeats on `VoiceTag::Echo` voices, every mode) and the 16 ch stereo delay fed by send buses (`StereoDelay`); effects on the main output and on each track, 16 and 32 ch (`FxChain`: drive, filter, phaser, flanger, tape, chorus, reverb, compressor; a track's voices on a bus of their own, `Tap`, while its effects are on, mixed before and after them by its Insert); sub-oscillator; two LFOs per sound; sequencer playback; register capture | `Engine.h`, `src/EngineImpl.h`, `src/StereoDelay.h`, `src/FxChain.h`, `src/Sequencer.cpp`, `VirtualChannel.h`, `Mfp68901.h`, `DrumKit.h`, `Dma.h`, `Pitch.h`, `Sequence.h`, `Params.h` |
| `src/ymseq` (`ymseq`) | Sequencer editing model: patterns of up to 256 steps (32 patterns, 4 banks × 8), lane edits, euclidean generator, Song (extended with Rest/Note-off/Loop), Ticks timing, CMD row, undo history (50 steps) | `Pattern.h`, `Edit.h`, `Song.h`, `Project.h`, `Undo.h`, `Timing.h`, `Commands.h`, `Euclid.h` |
| `src/ymio` (`ymio`) | File formats (section 5): YM, LHA, SNDH (+ICE), SMF, WAV, FLAC, MP3, ZIP, XM, MOD, S3M, OKT, register dumps | `YmFile.h`, `YmPlayer.h`, `Sndh.h`, `SndhWriter.h`, `YmWriter.h`, `Lzh.h`, `Smf.h`, `Wav.h`, `Flac.h`, `Mp3.h`, `Zip.h`, `Xm.h`, `Mod.h`, `S3m.h`, `Okt.h` |
| `src/plugincore` (`stym_plugincore`) | Plugin core without JUCE: parameter table, parameter→engine mapping, plugin state, `Driver` (runs the engine on the audio thread), lock-free primitives, offline render, exports/imports, MIDI learn, `EngineStatus` | `Parameters.h`, `Mapping.h`, `State.h`, `Driver.h`, `Mailbox.h`, `TripleBuffer.h`, `EngineStatus.h`, `Offline.h` |
| `src/assets` (`stym_assets`) | The Assets folder: where it is (`setFolder`, `STYM2149_ASSETS`), its files read once and kept (`file`, `text`, `list`), PNG decoding and inflate. The fonts, icons, factory sounds, demo songs, sc68 replays, STYMREPL binaries and factory controllers are read from it, not compiled in; the Information demo's files are compiled in (`assets/README.md`) | `Assets.h`, `Inflate.h` |
| `src/gemui` (`gemui`) | GEM desktop drawn pixel by pixel into a framebuffer: widgets, EmuTOS fonts, `Painter`/`Surface`, menus, alerts, scroll panes, tooltips. Depends only on `stym_assets` (its fonts and pictures) | `Desktop.h`, `Widget.h`, `Controls.h`, `Painter.h`, `Surface.h`, `Font.h`, `Menu.h`, `Alert.h`, `Scroll.h` |
| `src/pluginui` (`stym_pluginui`) | The editor: `MainWindow` and 18 floating window classes, the `Host` interface, `EditorSession`, File menu, export jobs, tooltip languages | `MainWindow.h`, `Host.h`, `Session.h`, `FileMenu.cpp`, `BackgroundJob.h`, `TipLanguage.h`, `TipCatalog.cpp` |
| `src/plugin` (`STYM2149`) | JUCE glue: `StymProcessor` (AudioProcessor) and `StymEditor` (AudioProcessorEditor + `pluginui::Host`) | `PluginProcessor.h/.cpp`, `PluginEditor.h/.cpp` |

`ymengine` is compiled with `-ffp-contract=off` (non-MSVC) for bit parity with the prototype
(`src/ymengine/CMakeLists.txt`).

### Dependency graph

Built from the `target_link_libraries` calls of each `CMakeLists.txt`. Solid arrows are `PUBLIC`, dashed arrows
`PRIVATE`.

```mermaid
graph TD
  plugin["STYM2149<br/>src/plugin (JUCE 8)"] -.-> pluginui["stym_pluginui"]
  plugin -.-> plugincore["stym_plugincore"]
  plugin -.-> juce["juce::juce_audio_utils<br/>+ clap_juce_extensions_plugin"]
  pluginui --> gemui["gemui"]
  pluginui --> plugincore
  plugincore --> ymengine["ymengine"]
  plugincore --> ymseq["ymseq"]
  plugincore --> ymio["ymio"]
  ymseq --> ymengine
  ymio --> ymcore["ymcore"]
  ymio --> ymengine
  ymio -.-> aamachine["stym_atariaudio_machine<br/>(68000 Musashi, MFP, STE DAC)"]
  ymio -.-> aatables["stym_atariaudio_tables<br/>(headers)"]
  ymio -.-> lame["stym_lame<br/>(LAME 3.100, MP3 encoder)"]
  ymengine --> ymcore
  ymcore -.-> aatables
  gemui --> assets["stym_assets<br/>src/assets (Assets folder)"]
  ymio --> assets
```

`ymio` also links `Threads::Threads` publicly. Third-party code (`cmake/AtariAudio.cmake`, `cmake/Lame.cmake`,
`cmake/Juce.cmake`): `third_party/AtariAudio` (MIT) gives an INTERFACE target for its tables, a static machine used
to play SNDH, and `stym_atariaudio` (the rest, built only with tests, never linked into the plugin);
`third_party/lame` (LGPL) gives `stym_lame`, LAME's encoder built as plain C for the MP3 export; JUCE 8.0.15 and
clap-juce-extensions are fetched with `FetchContent` and their commits are checked (`stym_check_commit`).

The Assets folder is read at run time: `src/plugin` finds it with `findAssets` (`DataFolders.cpp`); the tests
and tools read the build's, `<build>/Assets`, through `stym_dev_assets` (`cmake/AssetsFolder.cmake`).

Tools and tests: `stym_tools_common` (PNG codec, file reading) ← `ym2wav` (+`ymio`), `stym_gemshot_scenes`
(+`stym_pluginui`) ← `gemshot`; `ymbench` → `ymengine`. Test executables are listed in section 7.

## 2. Threads

| Thread | Entry points | What runs there |
|---|---|---|
| Audio (host) | `StymProcessor::processBlock` (`src/plugin/PluginProcessor.cpp:176`) | Reads the host parameters into `values_`; drains the screen/command FIFO; converts host MIDI (MIDI-learn messages go to `learnFifo_`, note on/off and CC 120/123 are copied to `hostNoteFifo_`); reads the play head into `HostTransport`; `Driver::process` (`Driver.cpp:804`): takes a new `Snapshot`, applies changed parameters (`sync`), runs the register recorder, swaps the YM Player slot, plays MIDI events, renders in segments, renders the YM Player; then `EngineStatusTap::capture` |
| Message (JUCE) | `ServiceTimer` at 30 Hz → `serviceMessageThread` (`PluginProcessor.cpp:58`, `:363`); `StymEditor` timer at 30 Hz → `frame()` (`PluginEditor.cpp:131`, `:225`); mouse/keyboard callbacks | Tells the host about parameters changed by MIDI CCs (with gestures); `Driver::service` (builds engines requested by the audio thread, destroys retired objects); collects a finished recorder take; updates latency. Editor: `MainWindow::tick` (`MainWindow.cpp:1114`) re-reads parameters, non-parameter state (`extrasVersion`), `EngineStatus`, host notes and learn messages, then repaints. File dialogs, imports (YM/SNDH, MIDI, tracker songs, Patches library, Digidrum and DMA audio samples) run here, in the dialog callbacks |
| Any host thread | `prepareToPlay`, `getStateInformation`, `setStateInformation` | Under `controlLock_` (`PluginProcessor.h:171`), which the audio thread never takes |
| Export worker | `pluginui::BackgroundJob` (`BackgroundJob.h`), started by `MainWindow::startJob` (`FileMenu.cpp:295`) | One job at a time: MIDI, WAV/stems and register exports. The job works on copies of the parameters and `NonParamState`, renders with its own `OfflineRender` (a second `Driver` and engine, `Offline.h`), honours a cancel flag; `done` runs on the message thread from `MainWindow::tick` via `poll()`. The desktop shows the busy pointer meanwhile |
| Length worker | `StymProcessor::measureProject` (`PluginProcessor.cpp`) | One thread per project loaded in the YM Player: `plugincore::measureProject` renders a copy of the project with its own `OfflineRender` at 8000 Hz up to the sequencer's stop (one hour at most) and keeps the total and the first frame of each Song entry under `lengthLock_`; a new load or the processor's destruction cancels it (`measureCancel_`) and joins it |
| SNDH worker | `ymio::SndhStream` (`src/ymio/include/ymio/Sndh.h`) | One thread per `SndhStream` (started on the message thread when an SNDH playback is prepared): AtariAudio's 68000 machine runs about 0.5 s ahead (`Options::lookahead`) and fills a single-producer ring read by `SndhPlayer` on the audio thread |

The host may create and destroy the plugin off JUCE's message thread (LV2 on Linux): the processor's timer is a
separate `ServiceTimer` object, detached and destroyed safely in `~StymProcessor` (`PluginProcessor.cpp:55-113`).

### Real-time rules

- Audio-thread code is `noexcept` and must not allocate, lock, free or make system calls: `Engine::render`
  (`Engine.h` header), `ChipRenderer::reset/write/render` (`ChipRenderer.h`), `Driver::process` (`Driver.h:24`).
  `prepare()` functions allocate and run with the audio thread stopped or on the message thread.
- Objects handed to the audio thread are destroyed by the message thread (`Mailbox::retire` then `collect`).
- Fixed capacities instead of growth: `midi_` reserves 4096 events and stops there (`PluginProcessor.cpp:102`,
  `:205`); the driver queue holds 2048 events (`Driver::kQueue`, counter `droppedMidi()`); `Engine::kMaxEvents` is
  1024 per `render()`; full FIFOs drop messages.
- Exceptions, documented in code: offline rendering (`isNonRealtime()`) rebuilds the engine immediately, allocating
  (`Driver::requestConfig`, `Driver.cpp:318`); `Engine::setKit` recomputes the Chipdrum kit on the audio thread
  ("a few hundred microseconds, known limit", `Driver.cpp:291`).

How tests enforce them:

- CTest `realtime` (`tests/realtime/test_realtime.cpp`, S11): replaces global `new`/`delete` and, with glibc,
  `malloc`/`calloc`/`realloc`, then counts allocations inside real-time sections: `ChipRenderer` in 3 output modes
  × 3 rates with Raw/ST/STE chains, the YM file player, the voice engine, and `Driver` (engine swaps and YM Player
  included). Any allocation fails the test.
- `-DSTYM_RTSAN=ON` (clang ≥ 20, `tests/CMakeLists.txt:124`) builds the same test with `-fsanitize=realtime`; the
  sections are wrapped in `__rtsan_realtime_enter/exit`, so locks and blocking system calls also fail it.
- `tests/plugin/test_processor.cpp:468` ("no allocation in processBlock", tags `[processor][realtime]`): replaced
  `operator new`, or a malloc hook under ThreadSanitizer, counting only on the thread that calls `processBlock`
  (`thread_local g_watch`).
- `tests/plugin/test_stress.cpp`: an audio thread renders variable blocks while the message thread changes mode,
  machine, clock, chain and resampling, starts/stops the sequencer and opens/closes the editor; CI runs it under
  TSan.

## 3. Lock-free exchanges

| Data | Direction | Mechanism | Where |
|---|---|---|---|
| Host parameters | host → audio | JUCE parameter values read every block, clamped with `clampToSpec` | `PluginProcessor.cpp:180` |
| Screen notes and sequencer commands | editor → audio | `juce::AbstractFifo screenFifo_{256}` + `screenBuffer_` of 4 bytes (`UiCommand`, then 3 data bytes); single writer | `PluginProcessor.h:155`, `pushScreenMidi`/`pushSeqCommand` (`.cpp:259-267`) |
| Host notes for the editor | audio → editor | `hostNoteFifo_{256}`, emptied when the editor opens | `PluginProcessor.h:159` |
| MIDI learn captures | audio → editor | `MidiCapture` decides, `learnFifo_{256}` carries | `PluginProcessor.h:162`, `plugincore/MidiLearn.h` |
| Parameters changed by a CC | audio → message | `notifyFifo_{1024}`; the timer calls `setValueNotifyingHost` inside a gesture | `PluginProcessor.cpp:357-370` |
| Non-parameter settings | message → audio | `Mailbox<Snapshot> snapshots_` | `Driver.h:255`, `Driver::publish` (`Driver.cpp:176`), `takeSnapshot` (`:279`) |
| Engine rebuilds | audio → message (request), message → audio (engine) | atomic `request_` (serial, active flag, `ConfigKey`), then `Mailbox<EngineSlot> built_` | `Driver.h:280-281`, `service` (`Driver.cpp:182`) |
| YM Player | message → audio | `Mailbox<YmSlot> ymBox_`; status atomics (`ymOn_`, `ymPosition_`, `ymRegsLo_/Hi_`, `ymEnded_`…). A slot holds a tune's `YmPlayback`, or for File > Play... of a project an `OfflineRender` (a second `Driver`) built on the message thread from a copy of the project, rendered in the audio thread without allocating and stopped at its end. A cross-fade of the Player view's playlist keeps the outgoing slot (`ymFade_`) playing beside the new one for the fade, then retires it; the playback volume is an atomic gain ramped per chunk | `Driver.h` (`ymLoad`, `ymLoadProject`, `ymCrossfade`, `ymVolume`) |
| Register recorder | both | `std::atomic<RecBuffer*> recIn_/recOut_`, `recState_`, `recStop_` | `Driver.h:249-254` |
| Engine status | audio → editor | `TripleBuffer<EngineStatus>` inside `EngineStatusTap` | `EngineStatus.h:50` |
| SNDH capture | worker → audio | SPSC ring with atomic `head_`, `tail_`, `ready_` | `ymio/Sndh.h` (`SndhStream`) |
| Export result | worker → message | `BackgroundJob::finished_` / `cancel_` atomics | `BackgroundJob.h` |
| Latency | driver → any thread | `std::atomic<uint32_t> latency_`, announced to the host by the timer | `Driver.h:282`, `PluginProcessor.cpp:376` |

`ymcore::RegisterQueue` is also a fixed-capacity queue, but producer and consumer are on the same (audio) thread
(`RegisterQueue.h`).

**`Mailbox<T, Capacity = 16>`** (`plugincore/Mailbox.h`): the message thread `post()`s an object (an untaken
previous one is deleted by the exchange); the audio thread `take()`s it and later `retire()`s the object it
replaces into a ring of `Capacity` slots; the message thread `collect()`s and deletes retired objects. The audio
thread checks `canRetire()` before taking, so it never needs to free.

**`TripleBuffer<T>`** (`plugincore/TripleBuffer.h`): the writer fills `back()` and `publish()`es; the reader calls
`update()` and reads `front()`. Only the latest publication counts; no side ever waits.

**Snapshots.** Non-parameter settings (`NonParamState`) are edited only on the message thread, by copy: each
`StymProcessor::editExtras` copies the state, applies the edit, `sanitize`s it, bumps version counters for the kit,
each Digidrum sample and each DMA sample, and publishes `makeSnapshot()` (`PluginProcessor.cpp:151`, `:298`).
`Driver::publish` keeps one copy for itself (`latest_`, used to build new engines) and posts another
(`Driver.cpp:176`). At the start of each block the audio thread swaps in the newest snapshot and
`applySnapshotData` re-applies only what changed, according to the versions (`Driver.cpp:290`). The sequencer data
(`ymengine::SeqData`) shares its lanes with the editing model: `ymseq` stores lanes as `shared_ptr<const Lane>`,
copied only when modified (`Pattern.h`, `Sequence.h`), so publishing patterns copies pointers, not steps.

**Engine rebuilds.** A change of clock (the Custom clock's frequency included), output chain or resampling
(`ConfigKey`, `Mapping.h:66`) needs
`Engine::prepare` (allocations). The audio thread publishes the wanted key in `request_`, `Driver::service` builds
the `EngineSlot` on the message thread and posts it; the audio thread fades out, swaps and retires the old slot
(`Action::EngineSwap`). A change of voice mode or machine only fades and re-applies (`Action::ModeChange`,
`Driver::sync`, `Driver.cpp:373`).

**`EngineStatusTap`** (`plugincore/EngineStatus.h`, `src/EngineStatus.cpp`), formerly "Telemetry": after each
block the audio thread captures the mono mix of the main output into a 2048-sample ring and the output peaks;
every `sampleRate / 30` samples (`prepare`, `EngineStatus.cpp:13`) it publishes an `EngineStatus`: voice LEDs,
last note period, followed envelope stage/level, scope, `SeqStatus`, arpeggio step, track and output peaks,
128-point track scopes, DMA slots playing, Program Change per track. The editor reads it through
`Host::engineStatus()`, which returns `nullptr` when nothing new arrived (`PluginEditor.cpp:392`). This data never
leaves the machine (`EngineStatus.h:2`).

## 4. State

There are three kinds of persistent data; keep them apart.

| Data | Lifetime | Storage | Code |
|---|---|---|---|
| Plugin state | Saved in the host project | Binary blob from `getStateInformation` | `plugincore/State.h`, `State.cpp` |
| Editor session (tool, view, undo history, open windows and their places) | While the plugin instance lives; survives closing the editor; never saved | `pluginui::EditorSession` held by the processor | `pluginui/Session.h`, `StymProcessor::editorSession()` |
| User preferences | Per user, shared by all instances | JUCE `PropertiesFile` `Preferences.settings` + sibling JSON libraries | `StymEditor::userPreferences` (`PluginEditor.cpp`) |

### Parameters

1102 host parameters: 46 globals + 33 per track × 32 (`Parameters.h`; asserted in
`tests/unit/test_plugincore.cpp`, "Parameters: complete table"). The table is JUCE-free (`plugincore/Parameters.cpp`) and the processor
builds JUCE parameters from it (`makeParameter`, `PluginProcessor.cpp:15`): `Bool`, `Choice`, `Int` (step 1,
linear) or `Float` with a custom range (geometric for `envPeriod`).

- IDs are stable and never renamed once published: globals in camelCase (`master`, `voiceMode`,
  `chipClock`, …, `computer`, `chipClockHz`), track parameters `tNN_<field>` (`t01_level` … `t64_mono`). Display names
  "T3 Env Period"; JUCE groups `global` and `t01`…`t64`.
- `ParamSpec::version` is the JUCE `ParameterID` version (needed by AU): 1 for the first set, 2 for `freeTempo`,
  `swing`, `gate`, `gateAll`, `tNN_gate`, 3 for `computer`, 4 for `chipClockHz` (`since(...)` in `Parameters.cpp`), 12 for every parameter of tracks 17 to 32
  and for `masterMono` and `tNN_mono`, 13 for the 31 master effects `fx*` and for every parameter of tracks 33 to 64.
- Not automatable: the MIDI settings `midiRouting`, `velocity`, `bendRange`, `wheelDepth`, `arpClock`, …
  (`isMidiSetting`, `Parameters.cpp`), and `chipClockHz`, the frequency of the Custom chip clock
  (16 and 32 ch only), since each value builds a new engine.
- Values travel "in clear" (table units) in `ParamValues`. The driver diffs them against the last applied values
  at each block start (`Driver::sync`); a prototype MIDI CC that changes a parameter splits the render at its
  sample and is reported to the host (`Driver::controlChange`, `Driver.cpp:547`).

### Plugin state format

`encodeState` / `decodeState` (`State.cpp:603`, `:832`); the full field layout is documented at the top of
`State.h`, and field by field in `docs/FILE_FORMAT.md`. Little-endian: `"STYM"`, `u16` version
(`kStateVersion = 1`), `u16` flags (bits 0-3: `StateKind`, 0 for the host's state; bit 4: packed),
then chunks `fourcc, u32 length, body`, written in this order. Since the chunks are packed with deflate
(`assets::deflate`, read by `assets::inflate`; `unpackState` gives them back) after a u32 of their unpacked size,
and `PARM`, `TRKX` and the `INST` entries hold only what differs from a new project:

| Chunk | Written | Content |
|---|---|---|
| `PARM` | always | Count, then per parameter that differs from its default its ID string and `f32` value: state is matched by ID, not index |
| `TRKX` | always | Per-track non-parameter fields (ornament, arpeggio, Digidrum pad and the Digidrum of each pad, DMA slot…), only the tracks that differ from a new project's, each with its number and its own length |
| `GLBX` | always | Global non-parameter fields |
| `KIT ` | always | Chipdrum kit, 8 × 5 `f64` |
| `DIGI` | always | Digidrum samples, 4-bit values packed two per byte |
| `NAME` | if a track is named | Track names (ASCII, 8 chars max) |
| `SEQS`, `PATN`, `SONG` | always | Sequencer settings, created patterns (non-empty cells only), Song entries |
| `SNGX` | if a Song entry is special or a restart point | Extended Song |
| `INST` | if an instrument exists | Project instruments as compact JSON (Patches format) |
| `TSEQ` | if a track has instrument sequences | Sequences, timer waves, tuned buzzer, LFO (LFO 2; start phase), echo, FM wave, track effects, sub-oscillator, Insert, chip vibrato |
| `TIMG` | if not default | Ticks timing and groove |
| `NTAB` | if the project has one | The tune's table of note periods: its chip clock and the tone period of each MIDI note |
| `DMAS` | if not default | STE DMA bank: eight slots, or up to the last sample loaded (127 at most), then Start and End of each, then their names |
| `DIGS` | if not default | Digidrum editor slots (name, playback with Start and End, 8-bit source) |
| `STEM` | if not 4 MB | Memory of the Atari the samples share in the 3-channel modes |
| `RECD` | if a take exists | Register recorder take |
| `RSYN` | if a frame of the take carries a Zxx | Zxx of the take |
| `RFMW` | if a frame of the take plays an FM Voice | Steps of its FM Voice effects |
| `RFMS` | if a frame of the take plays an FM Voice in Semitones | Steps of those effects, in semitones |

The binary files of File > Load / Save are the same blob: a project (`.stym`, kind 0) is the state without
the recorder take; a pattern (`.stympat`, kind 1) carries `PATN` alone, a Song (`.stymsng`, kind 2) `SEQS`, `PATN`,
`SONG` and `SNGX`, a kit (`.stymkit`, kind 3) `KIT ` (`encodeNativeFile`, `readNativeFile` in `ProjectFiles.h`).
`setStateInformation` refuses any kind but 0.

Versioning: new data is added as new chunks or trailing fields while staying at version 1. Readers ignore
unknown chunks and parameters, default missing ones, clamp values, and default missing trailing track fields. A
newer version or unreadable blob is refused and `setStateInformation` keeps the current state
(`PluginProcessor.cpp:453`). Golden files `tests/data/state_v1.bin` and `tests/data/state_v1_m5.bin`
are read by `tests/unit/test_plugincore.cpp` (both) and `tests/plugin/test_processor.cpp` (`state_v1.bin`);
`STYM_STATE_GOLDEN_OUT=<file>` writes the reference state to a file, to regenerate it on purpose. After a
state load, a CLAP instance asks the host to rescan values (`is_clap`, `PluginProcessor.cpp:465`).

The Patches library, the one JSON file a user exchanges, has its own versioning: STYM2149 additions sit under a
`"stym"` key with `v: 1`, and a newer library is read for what is known, with an alert (`plugincore/ProjectFiles.h`).
The JSON preset, pattern, Song and kit files of the prototype are no longer written nor read.

### Preferences

`StymEditor::userPreferences()` opens `Preferences.settings` in a `STYM2149` folder: `~/.config/STYM2149` on Linux,
`Application Support/STYM2149` on macOS, `%APPDATA%\STYM2149` on Windows (JUCE's `userApplicationDataDirectory`).
The JUCE Standalone app keeps its audio and MIDI devices in its own `STYM2149.settings`: `~/.config` on Linux,
`Application Support` on macOS, and the same `%APPDATA%\STYM2149` folder on Windows. Before 0.9.0 the editor used
that name too, so on Windows both shared one file and every save by the Standalone app put back the preferences it
had read at launch. `StymEditor::openPreferences` copies the editor's keys from an old `STYM2149.settings` of the same
folder the first time `Preferences.settings` is created, leaving the Standalone app's keys (`audioSetup`,
`filterState`, `windowX`...) where they are. `createPluginFilter` reads `midiMap` from it so learned CCs work
with the editor closed (`PluginProcessor.cpp`).

Several copies of the Standalone app may run at once. `StandaloneSlot` (`StandaloneSlot.cpp`) takes the lowest
free number from 1 to 64, held by a `juce::InterProcessLock` named after the user for as long as the copy runs; copy
N > 1 uses `STYM2149 (N).settings` in the same folder and the window title `STYM2149 (N)`, which the GEM title repeats
(`Host::copyNumber`). A copy's file, created the first time, takes copy 1's audio device without its `MIDIINPUT`
elements and copy 1's window place moved by 32 pixels (`seedSlotSettings`); the session is not copied. The MIDI learn
map is the copy's own: `adoptMidiMap` gives copy 1 the `midiMap` of the preferences once and a new copy none, and
`standaloneSettings()` points `createPluginFilter` and the editor (`preference`/`setPreference`) at the copy's file. A
new copy whose seeded device is an ASIO driver shows a GEM alert at start (`usesAsio`, `asioNotice`,
`StymEditor::showAlert`). The rest of `Preferences.settings` and the libraries stay shared by all copies and every
plugin instance: the editor keeps the keys it changed and writes them half a second later after reading the file again
(`StymEditor::writePreferences`), since JUCE's `PropertiesFile` writes the whole set it holds and would put back values
another copy changed since. The libraries were already read again before each change.

The Standalone app saves no state at Quit: our `StandaloneApp.cpp` window and `StymEditor::quit` no longer
call `savePluginState`, and `systemRequestedQuit` asks with the Quit box. File > Configuration (`FileMenu.cpp`,
`Host::configuration`, `loadConfiguration`, `keepConfiguration`) writes and reads the processor's state as a host
would, and keeps the file's path in `configFile` and its bytes in `filterState` of the copy's settings, which JUCE's
holder reloads at the next start. `forgetUnsavedSession` drops a `filterState` without `configFile`: the session that
earlier versions saved at each Quit.

| Key / file | Used for |
|---|---|
| `zoom` | Editor window size 50-200 %, 100 % = 5/8 of the desktop's logical size, set by resizing the window (absent: chosen from the screen size, `autoZoom`) |
| `lastFolder` | Last folder of the file dialogs |
| `tooltips`, `tipLanguage` | Tooltips on/off, tooltip language (`en`, built in, or the code of a language file: `fr`, `de`, `es`, `pt`, `it` installed, others added by the user) |
| `midiMap` | MIDI learn map (JSON); in the Standalone app, in each copy's settings file instead |
| `noteNames`, `kbdLayout`, `seqCmdRow`, `wavFormat`, `wavRate` | Note naming, computer keyboard layout, display of the step command rows CMD, BPM, ENV, VIB, DLY and CUT (on when absent), WAV dialog defaults |
| `deskIcons` | Places of the desktop icons A, B and trash |
| `pixels` | `sharp` (absent) or `smooth`: glyphs and icons of the JUCE editor at a scale that is not whole (`JucePainter::Cache::setSharp`) |
| `Patches.json` (sibling file) | Patch library (`plugincore/Patches.h`) |
| `Digidrums.json` (sibling file) | Digidrum banks (`plugincore/DigidrumBanks.h`) |

`zoom` and `lastFolder` are handled by `StymEditor` itself; the other keys go through `Host::preference` /
`setPreference` in `src/pluginui`. Nothing in this file is part of the project.

## 5. File formats

Parsers and writers live in `ymio` (pure functions over byte spans, bounded reads); conversion to and from the
project model lives in `plugincore`; dialogs and jobs in `pluginui/src/FileMenu.cpp`.

| Format | ymio API | Project-side code | Used by |
|---|---|---|---|
| YM2!, YM3!, YM3b, YM5!, YM6! (plain or LHA) | `parseYm` (`YmFile.h`), `YmPlayer` (frames + timer effects, YM2 digidrums via `src/Ym2Drums.h`) | `YmTune`, `YmPlayback` (`plugincore/YmTune.h`); `RegisterImport` | File > Play... (YM Player window), `ym2wav`; File > Import > SNDH / YM file (patterns, `ymimport`) |
| LZH/LHA | `unpackLzh` (-lh0-, -lh4- to -lh7-, port of pylzh), `packLzh` (-lh5-) | `RegisterFiles` | YM loading, compressed YM6 export |
| SNDH (plain or ICE!) | `parseSndh`, `SndhCapture`, `SndhStream`, `SndhPlayer` (`Sndh.h`); `iceDepack` (`Ice.h`) | `YmTune`; `RegisterImport` (frames written by the emulated play routine) | YM Player; File > Import > SNDH / YM file (patterns) |
| maxYMiser song (.MYS) and voiceset (.MYV) | `parseMys`, `parseMyv`, `writeMys`, `writeMyv` (`MaxYm.h`); `MaxYmPlayer` (`MaxYmPlayer.h`: the replay routine, tick by tick) | `MaxYmImport` (frames of the player through `RegisterImport`, with the song's rows); `MaxYmExport` (capture of the register exports written as rows and instruments) | File > Import > Tracker song (told by its content), File > Export song > maxYMiser; `mymimport` |
| TTrak module (.TPM), instrument (.TPI), 4-bit sample (.4BI) | `parseTtrakModule`, `writeTtrakModule`, `parseTtrakInstrument`, `writeTtrakInstrument`, `parseTtrak4bi` (`TTrak.h`); `TtrakPlayer` (`TTrakPlayer.h`: the replay routine, tick by tick) | `TTrakImport` (ticks of the player through `RegisterImport`, with the module's rows); `TTrakExport` (the Song captured by `SongCapture`, as for `MaxYmExport`, written as rows and instruments, played back by `TtrakPlayer`) | File > Import > Tracker song (told by its content), File > Play..., File > Export song > TTrak; `ttrakimport` |
| Arkos Tracker song (.aks: ZIP of its XML, or the XML; Arkos Tracker 2 and 3) | `isArkosSong`, `parseArkos` (`Arkos.h`); `ArkosPlayer` (`ArkosPlayer.h`: port of Arkos Tracker 3's player, tick by tick) | `ArkosImport` (ticks of the player through `RegisterImport`, with the song's lines and positions) | File > Import > Tracker song (told by its content, the subsong on a slider), File > Play..., the playlist; `arkosimport` |
| SNDH writer | `sndhFile` (`SndhWriter.h`, 68000 routine via `src/Asm68k.h`) | `RegisterExport` (capture), `RegisterFiles` (writing) | Register exports (ST or STE) |
| VBL source, YM3, YM6 writers | `vblSource`, `ym3File`, `ym6File` (`YmWriter.h`) | `RegisterExport` (capture), `RegisterFiles` (writing) | Song/pattern register export, recorder take export |
| Standard MIDI File | `readSmf` (formats 0, 1), `writeSmf` (format 1) (`Smf.h`) | `MidiFiles` | MIDI import and export |
| WAV 16/24-bit, 32-bit float | `WavWriter` (`Wav.h`) over `ByteSink` | `AudioExport` | WAV export, YM Player's export |
| FLAC 16/24-bit | `FlacWriter` (`Flac.h`, written from RFC 9639: fixed predictors, Rice coding, stereo decorrelation) over `ByteSink` | `AudioExport` (`exportTune`, `exportProject`) | YM Player's export |
| MP3 (MPEG-1 layer III, constant bitrate) | `Mp3Writer` (`Mp3.h`, LAME 3.100) over `ByteSink` | `AudioExport` (`exportTune`, `exportProject`) | YM Player's export |
| ZIP (stored) | `ZipWriter` (`Zip.h`) | `AudioExport` | Stems export |
| XM 1.04 | `parseXm` (`Xm.h`) | `XmImport` (`importModule`, the format told by `moduleFormat`) | File > Import > Tracker song (patterns, Song, DMA instruments), File > Play... |
| MOD (ProTracker, FLT8, 15-sample Soundtracker) | `parseMod` (`Mod.h`), read into the XM shape | `XmImport` | The way of the XM import |
| S3M (Scream Tracker 3; AdLib parts left out) | `parseS3m` (`S3m.h`), read into the XM shape | `XmImport` | The way of the XM import |
| OKT (Oktalyzer, split channels) | `parseOkt` (`Okt.h`), read into the XM shape | `XmImport` | The way of the XM import |
| STYM2149 binary files (project, pattern, Song, kit) | — (`plugincore/State.h`) | `ProjectFiles` (`encodeNativeFile`, `readNativeFile`) | File > Load/Save, File > Play... |
| Patches / Digidrum libraries | — | `Patches`, `DigidrumBanks` | Patches and Digidrum windows |
| Audio files for samples | JUCE `AudioFormatManager::registerBasicFormats` | `Digidrum`, `DmaSample` conversions | `StymEditor::loadDigidrum` / `loadDmaSample` (`PluginEditor.cpp:641`, `:750`), a file chosen by `MainWindow::chooseSample` or dropped on a drawing |

Exports render offline (`OfflineRender`, `plugincore/Offline.h`): a second `Driver` plays the current pattern once
or the Song to its end, with forced internal clock; register exports capture one frame per replay tick in
Authentic 3ch (`RegisterExport.h`). Long writes go through `ymio::ByteSink` (`Host::createFile`): a temporary copy
that replaces the target only on `commit()`.

## 6. UI rendering

**gemui.** `Surface` is a framebuffer of 32-bit ARGB `Color` in logical pixels (`Surface.h`). `Painter`
(`Painter.h`) fills, frames, tiles 4×4 patterns, draws lines, glyphs and 1-bit bitmaps, and opacity groups
(`beginOpacity`/`endOpacity`) for greyed controls (GEM's dotted grey); never anti-aliased. `Widget`
(`Widget.h`) is a tree of non-owned children with a rectangle, visibility, and a tooltip (`tip()`, `tipAt()`).
`Desktop` (`Desktop.h`) stacks three layers (the root with its windows, owned by the caller; popup menus and modal
alerts, owned by the desktop), knows only logical pixels and a time given by the caller, dispatches mouse and
keyboard, runs timers on `tick(nowMs)`, and tracks up to `kMaxDirty = 16` disjoint dirty rectangles; `paint()`
repaints them and exposes `painted()`. Controls reproduce the prototype's CSS rules (`Controls.h`: `Label`,
`Button`, `Slider`, `ValueField`, `TextField`, `GroupBox`, `WindowFrame`, `TitleBar`, `FloatWindow`), plus
`MenuBar`/`MenuList` (`Menu.h`), `Alert`, `ScrollPane` and `ScrollBar` (`Scroll.h`; a vertical `Slider` drawn with
the pane's arrow cells). A horizontal `Slider` has an arrow at each end that moves it by one step and
passes a right click to `onContext`. `DeskIcon` is a decorative desktop icon that a held press drags,
and `Desktop::workTop` keeps the windows below the menu bar across the top of the desktop.

**Look.** The elements are drawn as GEM draws them on the Atari ST, measured on Devpac 3 screenshots:
a 19 px menu bar, menus of 16 px rows in a 1 px frame, a 2 px shadow on pop-up buttons and their menus
(`Button::setPopup`, `MenuList::open(..., overAnchor)`), button borders of 1, 2 (`Button::setExit`) or 3 px
(default) drawn inside the layout's box, dotted grey for every opacity group, outlined alert and dialog boxes.
`Look.h` keeps the prototype's look behind `prototypeLook()`; gemshot switches it on (`usePrototypeLook`) for the
scenes compared with the prototype's screenshots, so the places stay the same and only the drawing and the menu
geometry differ.

**Fonts.** EmuTOS glyphs (GPL v2 or later): the 8×16 system font (bitmaps for 8 to 16 px, quarter-pixel origins)
and the 8×8 and 6×6 fonts for small texts, read when the program starts from the BDF files of the Assets folder
(`assets/fonts/`, which `tools/gemfont/extract.mjs` and `emutos_small.mjs` made from EmuTOS; see
`assets/README.md`) by `src/gemui/src/FontData.cpp`, which rasterises the 8×16 at each size and quarter: 151
characters, including the accented Atari ST letters used by translated tooltips. Each 8×16 glyph keeps its place in
the EmuTOS cell; the prototype's TrueType started each one at the origin, and gemshot draws the prototype's
scenes with that placement (`tools/gemshot/PrototypeFont.cpp`, `Font::useSizes`). Characters outside the font
render as "?" (`Font.h`). Icons and drawn cursors are the PNG files of `assets/icons/`, rasterised from the
prototype's SVGs, read as `gemui::AssetBitmap` (`AssetPicture.h`): `src/pluginui/src/IconData.cpp` (with the Atari
logo), the EmuTOS desktop icons in `DeskIcons.cpp`, the application icons in `AppIcon.cpp`, the alert images in
`src/gemui/src/AlertIcons.cpp`. A missing or malformed file leaves its picture blank, and the editor says so when
the folder is missing.

**pluginui.** `MainWindow` (`MainWindow.h`) is a `gemui::Widget` owning the `Desktop` of 1600 × 1080 logical pixels
by default (`kWidth`, `kHeight`; `deskWidth()`, `deskHeight()` after Settings > Desktop columns and
rows, which `resizeDesktop` applies and `StymEditor::applyDesktopSize` follows), the main window and the floating windows (`SeqWindow`, `SongWindow`, `MixerWindow`,
`ArpWindow`, `ModulationWindow` (with its `SequencesPanel`, and `LfoPanel`), `KitWindow`, `PatchesWindow`, `InstrumentsWindow`,
`MasterFxWindow` (MASTER FX and TRACK FX in frames; with the Delay and the Echo of the former Effects window), `DmaWindow`, `RecorderWindow`, `YmPlayerWindow`, `DigidrumWindow`,
`CurveWindow`, `KbdWindow`, `HelpWindow`, and one `ScopeWindow` per track created on demand). The controls of the YM/MOD
Player are a `PlayerPanel`, held by `YmPlayerWindow` and by the `PlayerView`, which takes the place of the tabs and of
the instrument's frames in the Player view with its `VoiceMeters` and `PlaylistBox`. It knows neither JUCE nor the
processor: everything goes through `pluginui::Host` (`Host.h`), on the message thread. Hosts are `StymEditor`,
`FakeHost` in `tools/gemshot/Scenes.cpp`, and the `TestHost`/`FileHost` classes of `tests/gemui`.

**JUCE hosting** (`src/plugin/PluginEditor.cpp`). `StymEditor` is a `juce::AudioProcessorEditor`, a `juce::Timer`
and a `pluginui::Host`; it owns the `MainWindow` on the heap. Every 30 Hz `frame()` calls `MainWindow::tick` then
`flush()`, which takes the desktop's pending zones (`Desktop::takePending`) and draws each one, with the widgets
around it, into a software ARGB `juce::Image` at the screen's pixels (`draw`), then repaints those areas. The drawing
goes through `JucePainter` (`src/plugin/JucePainter.cpp`), a second backend of `gemui::Painter`: rectangles
on screen pixels, borders of one thickness, pattern cells and glyph or icon masks (juce::Path filled with
anti-aliasing) made once and cached, the framebuffer enlarged into whole blocks at a whole scale. `paint()` reads the
physical scale of its context (`getPhysicalPixelScaleFactor`), draws the whole desktop again when the image's size no
longer matches (`render`), then copies the image one to one. Mouse positions map back to logical pixels (`logical`),
keys to `gemui::KeyEvent`, GEM pointers to JUCE or drawn cursors. The size is 50 to 200 % (`kZoomMin/Max`), 100 % being
5/8 of the desktop's logical size and 160 % all of it (`zoomed`, `kZoomFull`): the editor is resizable with a fixed aspect ratio, and a host or
user resize becomes the stored `zoom` preference (`resized`); there is no Zoom menu.

**Tooltips.** The desktop shows a widget's tooltip after `kTipDelayMs = 700` ms when tooltips are on and passes each
one through `Desktop::translateTip` (`Desktop.h:97`). `MainWindow` sets that hook to `TipBook::translate` of the
chosen language: the `tipLanguage` preference, else the system language (`Host::systemLanguage`) when a file gives
it, else English. Tooltips are written in English in the code; menus and labels stay in English. English is
the only language built in: `src/pluginui/src/TipCatalog.cpp` (`tipcatalog::kLines`, generated by
`tools/tipcatalog/tipcatalog.py` from `tools/tipcatalog/en.txt`) lists every English line, for the template of a new
language and the tests. Every other language is a gettext PO file: French, German, Spanish, Portuguese and
Italian are `languages/*.po` in the sources, installed by the installers into `C:\ProgramData\STYM2149\Languages` (or `Languages` in the data folder chosen in the Windows installer, registry value `HKLM\SOFTWARE\PRISM\STYM2149\DataDir`),
`~/.local/share/STYM2149/Languages` (Linux, also the other XDG data folders) or `/Library/Application
Support/STYM2149/Languages` (macOS); the user's own files are in the Languages folder next to the preferences.
`Host::languageFiles` returns both (`TextFile::installed`), `MainWindow::scanTipLanguages` makes the menu of them
each time Options opens (a user's file first, over the installed file of its code), and `parseTipFile` reads a file.
`TipBook` translates line by line (`'\n'`) through its files, the first one first: exact lines through a hash map;
otherwise English patterns with placeholders `{1}`…`{9}`, each capturing a non-empty part of the line, the most
specific pattern (longest literal text) winning, the captures substituted into the translation. A line missing from
every file stays in English. Native-speaker review of the translations is still open (**TO CONFIRM**).

## 7. Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSTYM_BUILD_PLUGIN=ON   # presets: cmake --preset linux | windows | windows-x86
cmake --build build --parallel --target STYM2149_All STYM2149_CLAP STYM2149Player_All STYM2149PlayerCli STYM2149Synth_All STYM2149Synth_CLAP
```

| Option | Default | Effect |
|---|---|---|
| `STYM_BUILD_PLUGIN` | OFF | JUCE targets `STYM2149`, `STYM2149Player` and `STYM2149Synth` (Linux: VST3, VST2, LV2, Standalone; Windows x64: VST3, VST2, AAX, Standalone; Windows x86: VST3, VST2, Standalone; macOS: AU, VST3, VST2, AAX, Standalone; CLAP everywhere; VST2 from `third_party/vst2-juce`). Without it, only the core libraries are built |
| `STYM_BUILD_TOOLS`, `STYM_BUILD_TESTS` | OFF | The development tools and the tests are not part of this repository: leave both OFF |

The 68000 replay routine STYMREPL (`src/ymio/replay/STYMREPL.S`) is embedded as assembled binaries kept beside its
source; `cmake/Stymrepl.cmake` stops the configuration if the source changed without reassembling them with
`cmake -P tools/replay/build.cmake` (GNU 68000 assembler). `tools/replay/vasm_check.sh` assembles the same modes
with vasm in Devpac mode.

`.github/workflows/macos.yml` builds the universal macOS plugin on GitHub's hosted runners, validates it (`auval`,
pluginval level 10, clap-validator) and uploads the package.

## 8. Where to start for common changes

### Add a parameter

1. Append the field to `Global` or `Track` before `Count` (`Parameters.h:28-63`); `Computer` and `Track::Gate`
   were appended the same way. Host and state identify parameters by ID, never rename one.
2. Describe it in `globalSpec` / `trackSpec` (`Parameters.cpp:72`, `:104`) with `since(spec, N)`, N above the
   current highest version 3; add it to `isMidiSetting` if it must not be automatable.
3. Map it to the engine in `Mapping.cpp` (`toGlobal`, `toTrack`, `toMix`), and classify it in `Driver.cpp`:
   `isEngineGlobal` (`:49`), `isMixField` (`:37`), or `ConfigKey` if it needs an engine rebuild. MIDI CC mappings
   live in `Driver::controlChange` (`:547`; the prototype's controllers, CC 7 and 70-84).
4. Wire the control in `MainWindow.cpp` through `Host::beginGesture/setParam/endGesture`.
5. Update `tests/unit/test_plugincore.cpp` (count at `:252`; the byte-for-byte rewrite of `state_v1_m5.bin` needs
   the new `PARM` entry, as `withComputerParam` does).

### Add a floating window

1. Create `pluginui/include/pluginui/XxxWindow.h` and `src/XxxWindow.cpp` deriving `gemui::FloatWindow`, built
   from `MainWindow&` with `show()`, `refresh()` and `rectOf(id)` (`CurveWindow.h` is the smallest example); add the
   source to `src/pluginui/CMakeLists.txt`.
2. In `MainWindow.h`, add the member next to the others, a `friend` declaration and an accessor; open it from a
   menu, button or shortcut in `MainWindow.cpp`; add a `refreshEngineStatus` if it shows live engine data.
3. Register its name in `saveWindows` / `restoreWindows` (`MainWindow.cpp:2314`, `:2335`) so its place survives
   closing the editor.
4. Persistent data goes into `NonParamState` through `Host::editExtras` (and a state chunk); editor-only data
   into `EditorSession`.
5. Tests: a `tests/gemui/test_xxx_window.cpp` in the `stym_ui` list, a scene in `stymScenes()` of
   `tools/gemshot/Scenes.cpp` with its reference PNG in `tests/data/visual/stym`.
6. If you add a pure virtual to `Host`, `StymEditor`, `FakeHost`, `FileHost` and every `TestHost` in
   `tests/gemui` must implement it; most recent methods have a default body instead. A new sequencer command
   touches `UiCommand` (`Driver.h:44`, handled in `Driver.cpp`), `Host::SeqCommand` (`Host.h:58`) and the
   `kCommands` table in `StymEditor::seqCommand` (`PluginEditor.cpp:379`), indexed in `SeqCommand` order.

### Add a file format

1. Parser/writer in `src/ymio` (span in, bounded, no JUCE), listed in `src/ymio/CMakeLists.txt`, with unit tests in
   `tests/unit` (added to `stym_unit`) and samples under `tests/data`.
2. Conversion to/from `ParamValues` + `NonParamState` in `src/plugincore` (models: `XmImport.cpp`,
   `MidiFiles.cpp`, `RegisterFiles.cpp`).
3. Menu entry in `FileMenu.cpp`: `Host::chooseFileToOpen/Save`, `Host::readFile(path, maxBytes)` and apply on the
   message thread for imports; `startJob` with copies of the state, and `Host::createFile` for streamed output, for
   exports. Menu tests use `tests/gemui/FileHost.h` (in-memory disk).

### Add or fix a tooltip translation

1. Write the tooltip in English in the widget (`setTip` or `tipAt`).
2. Add the English line to `tools/tipcatalog/en.txt` and run `python3 tools/tipcatalog/tipcatalog.py`: it rewrites
   `TipCatalog.cpp` and `languages/template.pot`, and adds the line to each `languages/*.po` with an empty
   translation. Write the translation in its `msgstr` in each file; `{1}`…`{9}` for variable parts; only characters
   of the GEM font (capitals the Atari ST set lacks are written without accent). Run the tool again: it checks the
   files (`--check` only checks), drops the lines no longer used and adds the non-breaking space before French `:`
   `;` `?` `!`.
3. Build with `-DSTYM_BUILD_PLUGIN=ON` and run the `plugin` test: `tests/plugin/test_tooltips.cpp` opens the
   windows in several states and fails on any line missing from the catalogue or using a character outside the
   font, for each file of `languages/`; `STYM_TIPS_DUMP=<file>` lists every English line. Re-render `tip_fr` /
   `tip_de` if they change.
4. A missing glyph means extending `FALLBACK` in `tools/gemfont/raster.mjs`, regenerating the BDF files of
   `assets/fonts/` and `tools/gemshot/PrototypeFont.cpp` (the program reads the BDF files when it starts).
   A new language shipped with STYM2149 means one more PO file in `languages/` (copy `template.pot`, fill its
   header and translations); the installers take every `.po` file of the folder.
