# STYM2149 — assets: the folder of files the programs read at run time, the PNG decoder and the deflate
# decoder they share with ymio. No dependency: gemui links it too.
add_library(stym_assets STATIC
  src/Assets.cpp
  src/Inflate.cpp
  src/Deflate.cpp
)
target_include_directories(stym_assets PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(stym_assets PUBLIC cxx_std_20)
set_target_properties(stym_assets PROPERTIES POSITION_INDEPENDENT_CODE ON)
stym_warnings(stym_assets)
