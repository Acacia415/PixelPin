add_library(swooframe_core_annotations STATIC
    annotation_document.cpp
    undo_redo_stack.cpp
    geom_primitives.cpp
    brush_highlighter.cpp
    effect_primitives.cpp
    lens_primitives.cpp
    mosaic_primitives.cpp
    smart_erase.cpp
    text_feather_layout.cpp
    handle_hit_tester.cpp
    annotation_rasterizer.cpp
)
target_link_libraries(swooframe_core_annotations PUBLIC swooframe_contracts PRIVATE Qt6::Gui)

set(OpenCV_STATIC ON)
find_package(OpenCV 5.1 QUIET COMPONENTS core imgproc photo
    PATHS "${CMAKE_SOURCE_DIR}/runtime/opencv/x64/mingw/staticlib" "${CMAKE_SOURCE_DIR}/runtime/opencv"
    NO_DEFAULT_PATH)
if(OpenCV_FOUND)
    target_link_libraries(swooframe_core_annotations PRIVATE opencv_core opencv_imgproc opencv_photo)
    target_compile_definitions(swooframe_core_annotations PRIVATE SWOOFRAME_WITH_OPENCV)
endif()
