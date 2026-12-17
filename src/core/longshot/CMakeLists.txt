add_library(swooframe_core_longshot STATIC
    longshot_stitcher.cpp
    fixed_region_stripper.cpp
    band_phase_matcher.cpp
    stitch_canvas.cpp
)
target_link_libraries(swooframe_core_longshot PUBLIC swooframe_contracts PRIVATE swooframe_core_config)
