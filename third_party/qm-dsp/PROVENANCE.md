Subset of qm-dsp, the C++ library of the Centre for Digital Music, Queen Mary University of London (github.com/c4dm/qm-dsp), at commit e34a3cc188332ed7c33cd9257ef164de5b587191, GNU GPL version 2 or later (see COPYING). Used to guess the tempo of an imported register tune (D-1270).

Kept, each file identical to the commit's: `base/Window.h`, `base/Restrict.h`, `dsp/onsets/DetectionFunction.{h,cpp}`, `dsp/tempotracking/TempoTrackV2.{h,cpp}` and `DownBeat.{h,cpp}`, `dsp/phasevocoder/PhaseVocoder.{h,cpp}`, `dsp/transforms/FFT.{h,cpp}`, `dsp/rateconversion/Decimator.{h,cpp}`, `maths/MathUtilities.{h,cpp}`, `maths/MathAliases.h`, `maths/nan-inf.h`, `maths/KLDivergence.{h,cpp}` and the bundled kissfft (`ext/kissfft`: `kiss_fft.{c,h}`, `_kiss_fft_guts.h`, `tools/kiss_fftr.{c,h}`, `COPYING`, BSD licence, Mark Borgerding). Left out: everything else (the other estimators, the tests, the build files).

No file is changed. `cmake/Tempo.cmake` builds them into the static library `stym_tempo` (with `kiss_fft_scalar=double`, as qm-dsp's own build does).

Licence: GPL version 2 or later; STYM2149 is under the AGPLv3, compatible with the GPLv3, and its complete sources, qm-dsp's included, are distributed with it.
