add_library(pixelpin_core_ocr STATIC
    ort_session_pool.cpp
    ocr_language_packs.cpp
    windows_ocr.cpp
    ppocr_det_rec.cpp
    ocr_paragraph_layout.cpp
    qrcode_scanner.cpp
    third_party/quirc/quirc.c
    third_party/quirc/identify.c
    third_party/quirc/decode.c
    third_party/quirc/version_db.c
)
target_link_libraries(pixelpin_core_ocr PUBLIC pixelpin_contracts PRIVATE pixelpin_core_config pixelpin_ocr_text Qt6::Gui)

set(OpenCV_STATIC ON)
find_package(OpenCV 5.1 QUIET COMPONENTS imgproc geometry
    PATHS "${CMAKE_SOURCE_DIR}/runtime/opencv/x64/mingw/staticlib" "${CMAKE_SOURCE_DIR}/runtime/opencv"
    NO_DEFAULT_PATH)
if(OpenCV_FOUND)
    target_sources(pixelpin_core_ocr PRIVATE dbnet_regions_opencv.cpp)
    target_link_libraries(pixelpin_core_ocr PRIVATE opencv_imgproc opencv_geometry)
    target_compile_definitions(pixelpin_core_ocr PRIVATE PIXELPIN_WITH_OPENCV_OCR)
else()
    target_sources(pixelpin_core_ocr PRIVATE dbnet_regions.cpp)
endif()
if(WIN32)
    target_link_libraries(pixelpin_core_ocr PRIVATE runtimeobject)
endif()
if(TARGET pixelpin::onnxruntime)
    get_target_property(_ort_headers pixelpin::onnxruntime INTERFACE_INCLUDE_DIRECTORIES)
    target_include_directories(pixelpin_core_ocr SYSTEM PRIVATE "${_ort_headers}")
    target_compile_definitions(pixelpin_core_ocr PRIVATE PIXELPIN_WITH_ORT ORT_API_MANUAL_INIT)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    set_source_files_properties(
        third_party/quirc/quirc.c third_party/quirc/identify.c
        third_party/quirc/decode.c third_party/quirc/version_db.c
        PROPERTIES COMPILE_OPTIONS "-Wno-sign-compare")
endif()
