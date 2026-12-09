add_library(pixelpin_core_capture STATIC
    capture_backend.cpp
    display_topology.cpp
    dxgi_duplicator.cpp
    gdi_fallback_capture.cpp
    hdr_tonemapper.cpp
    image_codec.cpp
)
target_link_libraries(pixelpin_core_capture PUBLIC pixelpin_contracts PRIVATE Qt6::Gui)
if(WIN32)
    target_link_libraries(pixelpin_core_capture PRIVATE d3d11 dxgi gdi32 user32 shcore)
endif()
