if(WIN32)
    add_library(pixelpin_core_recorder STATIC
        recorder_controller.cpp
        recorder_configuration.cpp
        recording_spool.cpp
        mf_mp4_encoder.cpp
        wasapi_audio_mixer.cpp
        gif_webp_encoder.cpp
        gif_palette.cpp
        webp_lossless.cpp
        input_cam_compositor.cpp
        mf_camera.cpp
        camera_feed.cpp
    )
    target_link_libraries(pixelpin_core_recorder PUBLIC pixelpin_contracts PRIVATE
        pixelpin_core_capture pixelpin_core_config Qt6::Gui
        mf mfplat mfreadwrite mfuuid ole32 uuid user32)
endif()
