add_library(swooframe_core_capture STATIC
    capture_backend.cpp
    display_topology.cpp
    dxgi_duplicator.cpp
    gdi_fallback_capture.cpp
    hdr_tonemapper.cpp
    image_codec.cpp
    image_export_exif.cpp
)
target_link_libraries(swooframe_core_capture PUBLIC swooframe_contracts PRIVATE Qt6::Gui)

set(OpenCV_STATIC ON)
find_package(OpenCV 5.1 QUIET COMPONENTS imgcodecs imgproc
    PATHS "${CMAKE_SOURCE_DIR}/runtime/opencv/x64/mingw/staticlib" "${CMAKE_SOURCE_DIR}/runtime/opencv"
    NO_DEFAULT_PATH)
if(OpenCV_FOUND)
    target_sources(swooframe_core_capture PRIVATE extended_image_codec.cpp)
    target_link_libraries(swooframe_core_capture PRIVATE opencv_imgcodecs opencv_imgproc)
    target_compile_definitions(swooframe_core_capture PRIVATE SWOOFRAME_WITH_EXTENDED_RASTER)
endif()

find_library(SWOOFRAME_AVIF_LIBRARY NAMES avif PATHS "${CMAKE_SOURCE_DIR}/runtime/avif/lib" NO_DEFAULT_PATH)
find_path(SWOOFRAME_AVIF_INCLUDE_DIR NAMES avif/avif.h PATHS "${CMAKE_SOURCE_DIR}/runtime/avif/include" NO_DEFAULT_PATH)
if(SWOOFRAME_AVIF_LIBRARY AND SWOOFRAME_AVIF_INCLUDE_DIR)
    find_package(Threads REQUIRED)
    target_sources(swooframe_core_capture PRIVATE avif_codec.cpp)
    target_include_directories(swooframe_core_capture PRIVATE "${SWOOFRAME_AVIF_INCLUDE_DIR}")
    target_link_libraries(swooframe_core_capture PRIVATE "${SWOOFRAME_AVIF_LIBRARY}" Threads::Threads)
    target_compile_definitions(swooframe_core_capture PRIVATE SWOOFRAME_WITH_AVIF)
endif()
if(WIN32)
    target_link_libraries(swooframe_core_capture PRIVATE d3d11 dxgi gdi32 user32 shcore)
endif()
