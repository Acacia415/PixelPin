add_library(pixelpin_core_annotations STATIC
    annotation_document.cpp
    undo_redo_stack.cpp
    geom_primitives.cpp
    brush_highlighter.cpp
    effect_primitives.cpp
    text_feather_layout.cpp
    handle_hit_tester.cpp
    annotation_rasterizer.cpp
)
target_link_libraries(pixelpin_core_annotations PUBLIC pixelpin_contracts PRIVATE Qt6::Gui)
