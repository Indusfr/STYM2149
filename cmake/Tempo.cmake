# The tempo estimators read on the audio render of an imported tune: qm-dsp (third_party/qm-dsp, Centre for
# Digital Music, Queen Mary University of London, GPL 2 or later; DetectionFunction, TempoTrackV2 and DownBeat with
# what they use, kissfft BSD) and MiniBPM (third_party/minibpm, Breakfast Quay, GPL 2 or later). Sources unmodified,
# see their PROVENANCE.md; linked into plugincore.
set(STYM_QMDSP_DIR "${CMAKE_SOURCE_DIR}/third_party/qm-dsp")
set(STYM_MINIBPM_DIR "${CMAKE_SOURCE_DIR}/third_party/minibpm")
add_library(stym_tempo STATIC
  "${STYM_QMDSP_DIR}/dsp/onsets/DetectionFunction.cpp"
  "${STYM_QMDSP_DIR}/dsp/tempotracking/TempoTrackV2.cpp"
  "${STYM_QMDSP_DIR}/dsp/tempotracking/DownBeat.cpp"
  "${STYM_QMDSP_DIR}/dsp/phasevocoder/PhaseVocoder.cpp"
  "${STYM_QMDSP_DIR}/dsp/transforms/FFT.cpp"
  "${STYM_QMDSP_DIR}/dsp/rateconversion/Decimator.cpp"
  "${STYM_QMDSP_DIR}/maths/MathUtilities.cpp"
  "${STYM_QMDSP_DIR}/maths/KLDivergence.cpp"
  "${STYM_QMDSP_DIR}/ext/kissfft/kiss_fft.c"
  "${STYM_QMDSP_DIR}/ext/kissfft/tools/kiss_fftr.c"
  "${STYM_MINIBPM_DIR}/MiniBpm.cpp")
target_include_directories(stym_tempo SYSTEM PUBLIC "${STYM_QMDSP_DIR}" "${STYM_MINIBPM_DIR}")
target_include_directories(stym_tempo PRIVATE "${STYM_QMDSP_DIR}/ext/kissfft" "${STYM_QMDSP_DIR}/ext/kissfft/tools")
# qm-dsp's FFT takes kissfft in double precision.
target_compile_definitions(stym_tempo PRIVATE kiss_fft_scalar=double)
if(MSVC)
  target_compile_options(stym_tempo PRIVATE /W0)
  target_compile_definitions(stym_tempo PRIVATE _USE_MATH_DEFINES NOMINMAX _CRT_SECURE_NO_WARNINGS)
  # qm-dsp's headers use M_PI, which MSVC's <cmath> defines only with _USE_MATH_DEFINES: also for the code that
  # includes them (plugincore's TempoGuess.cpp).
  target_compile_definitions(stym_tempo INTERFACE _USE_MATH_DEFINES)
else()
  target_compile_options(stym_tempo PRIVATE -w)
endif()
if(UNIX)
  target_link_libraries(stym_tempo PRIVATE m)
endif()
set_target_properties(stym_tempo PROPERTIES POSITION_INDEPENDENT_CODE ON)
