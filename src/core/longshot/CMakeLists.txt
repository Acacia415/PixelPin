add_library(pixelpin_core_longshot STATIC
    longshot_stitcher.cpp
    fixed_region_stripper.cpp
    band_phase_matcher.cpp
    stitch_canvas.cpp
)
target_link_libraries(pixelpin_core_longshot PUBLIC pixelpin_contracts PRIVATE pixelpin_core_config)
