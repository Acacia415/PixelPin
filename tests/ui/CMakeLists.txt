add_executable(test_ui_foundation_and_desktop
    test_ui_foundation_and_desktop.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_foundation_and_desktop PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_link_libraries(test_ui_foundation_and_desktop PRIVATE
    swooframe_ui_foundation
    swooframe_ui_desktop
    swooframe_fakes
    Qt6::Test
)
add_test(NAME UiFoundationAndDesktopSuite COMMAND test_ui_foundation_and_desktop)
set_tests_properties(UiFoundationAndDesktopSuite PROPERTIES
    LABELS "ui;m1"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_fluent_theme_b1 test_ui_fluent_theme_b1.cpp)
set_target_properties(test_ui_fluent_theme_b1 PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_fluent_theme_b1 PRIVATE
    swooframe_ui_foundation
    Qt6::Test
)
add_test(NAME UiFluentThemeB1Suite COMMAND test_ui_fluent_theme_b1)
set_tests_properties(UiFluentThemeB1Suite PROPERTIES
    LABELS "ui;m1;fluent"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_fluent_toolbar_b2 test_ui_fluent_toolbar_b2.cpp)
set_target_properties(test_ui_fluent_toolbar_b2 PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_fluent_toolbar_b2 PRIVATE
    swooframe_ui_toolbar
    swooframe_ui_foundation
    Qt6::Test
)
add_test(NAME UiFluentToolbarB2Suite COMMAND test_ui_fluent_toolbar_b2)
set_tests_properties(UiFluentToolbarB2Suite PROPERTIES
    LABELS "ui;m2;fluent"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_fluent_settings_b3 test_ui_fluent_settings_b3.cpp)
set_target_properties(test_ui_fluent_settings_b3 PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_fluent_settings_b3 PRIVATE
    swooframe_ui_settings
    swooframe_ui_foundation
    swooframe_fakes
    Qt6::Test
)
add_test(NAME UiFluentSettingsB3Suite COMMAND test_ui_fluent_settings_b3)
set_tests_properties(UiFluentSettingsB3Suite PROPERTIES
    LABELS "ui;m5;fluent"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_overlay_m1
    test_ui_overlay_m1.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_overlay_m1 PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_link_libraries(test_ui_overlay_m1 PRIVATE
    swooframe_ui_overlay
    swooframe_ui_foundation
    swooframe_fakes
    Qt6::Test
)
add_test(NAME UiOverlayM1Suite COMMAND test_ui_overlay_m1)
set_tests_properties(UiOverlayM1Suite PROPERTIES
    LABELS "ui;m1"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_capture_presets test_ui_capture_presets.cpp)
set_target_properties(test_ui_capture_presets PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_capture_presets PRIVATE swooframe_ui_overlay Qt6::Test)
add_test(NAME UiCapturePresetsSuite COMMAND test_ui_capture_presets)
set_tests_properties(UiCapturePresetsSuite PROPERTIES LABELS "ui;m1" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_capture_hover test_ui_capture_hover.cpp)
set_target_properties(test_ui_capture_hover PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_capture_hover PRIVATE swooframe_ui_overlay swooframe_fakes Qt6::Test)
add_test(NAME UiCaptureHoverSuite COMMAND test_ui_capture_hover)
set_tests_properties(UiCaptureHoverSuite PROPERTIES LABELS "ui;m1" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_toolbar_and_canvas_m2
    test_ui_toolbar_and_canvas_m2.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_toolbar_and_canvas_m2 PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_link_libraries(test_ui_toolbar_and_canvas_m2 PRIVATE
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_fakes
    Qt6::Test
)
add_test(NAME UiToolbarAndCanvasM2Suite COMMAND test_ui_toolbar_and_canvas_m2)
set_tests_properties(UiToolbarAndCanvasM2Suite PROPERTIES
    LABELS "ui;m2"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_save_export test_ui_save_export.cpp)
set_target_properties(test_ui_save_export PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_save_export PRIVATE swooframe_ui_overlay swooframe_ui_pin swooframe_ui_settings Qt6::Test)
add_test(NAME UiSaveExportSuite COMMAND test_ui_save_export)
set_tests_properties(UiSaveExportSuite PROPERTIES LABELS "ui;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_release_dialog test_ui_release_dialog.cpp "${CMAKE_SOURCE_DIR}/assets/assets.qrc")
set_target_properties(test_ui_release_dialog PROPERTIES AUTOMOC ON AUTORCC ON)
target_link_libraries(test_ui_release_dialog PRIVATE swooframe_ui_settings Qt6::Test)
add_test(NAME UiReleaseDialogSuite COMMAND test_ui_release_dialog)
set_tests_properties(UiReleaseDialogSuite PROPERTIES LABELS "ui;fluent" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_settings_caption test_ui_settings_caption.cpp)
set_target_properties(test_ui_settings_caption PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_settings_caption PRIVATE swooframe_ui_settings Qt6::Test)
add_test(NAME UiSettingsCaptionSuite COMMAND test_ui_settings_caption)
set_tests_properties(UiSettingsCaptionSuite PROPERTIES LABELS "ui;m5" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_settings_ignored_processes test_ui_settings_ignored_processes.cpp)
set_target_properties(test_ui_settings_ignored_processes PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_settings_ignored_processes PRIVATE swooframe_ui_settings Qt6::Test)
add_test(NAME UiSettingsIgnoredProcessesSuite COMMAND test_ui_settings_ignored_processes)
set_tests_properties(UiSettingsIgnoredProcessesSuite PROPERTIES LABELS "ui;m5" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_automatic_mosaic
    test_ui_automatic_mosaic.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_automatic_mosaic PROPERTIES AUTOMOC ON AUTORCC ON)
target_link_libraries(test_ui_automatic_mosaic PRIVATE swooframe_ui_overlay swooframe_fakes Qt6::Test)
add_test(NAME UiAutomaticMosaicSuite COMMAND test_ui_automatic_mosaic)
set_tests_properties(UiAutomaticMosaicSuite PROPERTIES LABELS "ui;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_pin_and_workflows_m3
    test_ui_pin_and_workflows_m3.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_pin_and_workflows_m3 PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_link_libraries(test_ui_pin_and_workflows_m3 PRIVATE
    swooframe_ui_workflows
    swooframe_ui_pin
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_fakes
    Qt6::Test
)
add_test(NAME UiPinAndWorkflowsM3Suite COMMAND test_ui_pin_and_workflows_m3)
set_tests_properties(UiPinAndWorkflowsM3Suite PROPERTIES
    LABELS "ui;m3"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_pin_lock_tip test_ui_pin_lock_tip.cpp)
set_target_properties(test_ui_pin_lock_tip PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_pin_lock_tip PRIVATE swooframe_ui_pin Qt6::Test)
add_test(NAME UiPinLockTipSuite COMMAND test_ui_pin_lock_tip)
set_tests_properties(UiPinLockTipSuite PROPERTIES LABELS "ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_pin_archive test_ui_pin_archive.cpp)
set_target_properties(test_ui_pin_archive PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_pin_archive PRIVATE swooframe_ui_pin Qt6::Test)
add_test(NAME UiPinArchiveSuite COMMAND test_ui_pin_archive)
set_tests_properties(UiPinArchiveSuite PROPERTIES LABELS "ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_shortcuts test_ui_shortcuts.cpp)
set_target_properties(test_ui_shortcuts PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_shortcuts PRIVATE swooframe_ui_pin swooframe_fakes Qt6::Test)
add_test(NAME UiShortcutRoutingSuite COMMAND test_ui_shortcuts)
set_tests_properties(UiShortcutRoutingSuite PROPERTIES LABELS "ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_pin_mouse test_ui_pin_mouse.cpp)
set_target_properties(test_ui_pin_mouse PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_pin_mouse PRIVATE swooframe_ui_pin swooframe_fakes Qt6::Test)
add_test(NAME UiPinMouseSuite COMMAND test_ui_pin_mouse)
set_tests_properties(UiPinMouseSuite PROPERTIES LABELS "ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_image_edit test_ui_image_edit.cpp)
set_target_properties(test_ui_image_edit PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_image_edit PRIVATE swooframe_ui_workflows Qt6::Test)
add_test(NAME UiImageEditSuite COMMAND test_ui_image_edit)
set_tests_properties(UiImageEditSuite PROPERTIES LABELS "ui;m4" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_workflow_hud_theme test_ui_workflow_hud_theme.cpp)
set_target_properties(test_ui_workflow_hud_theme PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_workflow_hud_theme PRIVATE swooframe_ui_workflows Qt6::Test)
add_test(NAME UiWorkflowHudThemeSuite COMMAND test_ui_workflow_hud_theme)
set_tests_properties(UiWorkflowHudThemeSuite PROPERTIES LABELS "ui;fluent;m4;m5" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_longshot test_ui_longshot.cpp)
set_target_properties(test_ui_longshot PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_longshot PRIVATE swooframe_ui_workflows Qt6::Test)
add_test(NAME UiLongShotSuite COMMAND test_ui_longshot)
set_tests_properties(UiLongShotSuite PROPERTIES LABELS "ui;m4" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_translate_and_longshot_m4
    test_ui_translate_and_longshot_m4.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_translate_and_longshot_m4 PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_link_libraries(test_ui_translate_and_longshot_m4 PRIVATE
    swooframe_ui_workflows
    swooframe_ui_pin
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_fakes
    Qt6::PrintSupport
    Qt6::Test
)
add_test(NAME UiTranslateAndLongshotM4Suite COMMAND test_ui_translate_and_longshot_m4)
set_tests_properties(UiTranslateAndLongshotM4Suite PROPERTIES
    LABELS "ui;m4"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

if(TARGET swooframe_core_annotations)
    add_executable(test_ui_annotation_preview test_ui_annotation_preview.cpp)
    set_target_properties(test_ui_annotation_preview PROPERTIES AUTOMOC ON)
    target_link_libraries(test_ui_annotation_preview PRIVATE swooframe_ui_overlay swooframe_core_annotations Qt6::Test)
    add_test(NAME UiAnnotationPreviewSuite COMMAND test_ui_annotation_preview)
    set_tests_properties(UiAnnotationPreviewSuite PROPERTIES LABELS "ui;core;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(test_ui_capture_crop_annotations test_ui_capture_crop_annotations.cpp)
    set_target_properties(test_ui_capture_crop_annotations PROPERTIES AUTOMOC ON)
    target_link_libraries(test_ui_capture_crop_annotations PRIVATE swooframe_ui_overlay swooframe_core_annotations Qt6::Test)
    add_test(NAME UiCaptureCropAnnotationsSuite COMMAND test_ui_capture_crop_annotations)
    set_tests_properties(UiCaptureCropAnnotationsSuite PROPERTIES LABELS "ui;core;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(test_ui_mosaic_move test_ui_mosaic_move.cpp)
    set_target_properties(test_ui_mosaic_move PROPERTIES AUTOMOC ON)
    target_link_libraries(test_ui_mosaic_move PRIVATE swooframe_ui_pin swooframe_ui_overlay swooframe_core_annotations Qt6::Test)
    add_test(NAME UiMosaicMoveSuite COMMAND test_ui_mosaic_move)
    set_tests_properties(UiMosaicMoveSuite PROPERTIES LABELS "ui;core;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

add_executable(test_ui_ocr_text_compatibility test_ui_ocr_text_compatibility.cpp)
set_target_properties(test_ui_ocr_text_compatibility PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_ocr_text_compatibility PRIVATE swooframe_ui_workflows Qt6::Test)
add_test(NAME UiOcrTextCompatibilitySuite COMMAND test_ui_ocr_text_compatibility)
set_tests_properties(UiOcrTextCompatibilitySuite PROPERTIES LABELS "ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_annotation_gestures test_ui_annotation_gestures.cpp)
set_target_properties(test_ui_annotation_gestures PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_annotation_gestures PRIVATE swooframe_ui_overlay Qt6::Test)
add_test(NAME UiAnnotationGestureSuite COMMAND test_ui_annotation_gestures)
set_tests_properties(UiAnnotationGestureSuite PROPERTIES LABELS "ui;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_capture_interaction test_ui_capture_interaction.cpp)
set_target_properties(test_ui_capture_interaction PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_capture_interaction PRIVATE swooframe_ui_overlay swooframe_fakes Qt6::Test)
add_test(NAME UiCaptureInteractionSuite COMMAND test_ui_capture_interaction)
set_tests_properties(UiCaptureInteractionSuite PROPERTIES LABELS "ui;m1" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_capture_toolbar_placement test_ui_capture_toolbar_placement.cpp)
set_target_properties(test_ui_capture_toolbar_placement PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_capture_toolbar_placement PRIVATE swooframe_ui_overlay swooframe_fakes Qt6::Test)
add_test(NAME UiCaptureToolbarPlacementSuite COMMAND test_ui_capture_toolbar_placement)
set_tests_properties(UiCaptureToolbarPlacementSuite PROPERTIES LABELS "ui;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_mark_toolbar test_ui_mark_toolbar.cpp)
set_target_properties(test_ui_mark_toolbar PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_mark_toolbar PRIVATE swooframe_ui_overlay swooframe_ui_settings swooframe_fakes Qt6::Test)
add_test(NAME UiMarkToolbarSuite COMMAND test_ui_mark_toolbar)
set_tests_properties(UiMarkToolbarSuite PROPERTIES LABELS "ui;m2" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_recording_devices test_ui_recording_devices.cpp)
set_target_properties(test_ui_recording_devices PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_recording_devices PRIVATE swooframe_ui_workflows Qt6::Test)
add_test(NAME UiRecordingDevicesSuite COMMAND test_ui_recording_devices)
set_tests_properties(UiRecordingDevicesSuite PROPERTIES
    LABELS "ui;m5"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_ui_desktop_action_options test_ui_desktop_action_options.cpp)
set_target_properties(test_ui_desktop_action_options PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_desktop_action_options PRIVATE swooframe_ui_desktop swooframe_ui_settings Qt6::Test)
add_test(NAME UiDesktopActionOptionsSuite COMMAND test_ui_desktop_action_options)
set_tests_properties(UiDesktopActionOptionsSuite PROPERTIES LABELS "ui;m1" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_ai_recognition_jobs test_ui_ai_recognition_jobs.cpp)
set_target_properties(test_ui_ai_recognition_jobs PROPERTIES AUTOMOC ON)
target_link_libraries(test_ui_ai_recognition_jobs PRIVATE swooframe_ui_workflows Qt6::Test)
add_test(NAME UiAiRecognitionJobsSuite COMMAND test_ui_ai_recognition_jobs)
set_tests_properties(UiAiRecognitionJobsSuite PROPERTIES LABELS "ui;m5" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_ui_recorder_ai_settings_m5
    test_ui_recorder_ai_settings_m5.cpp
    "${CMAKE_SOURCE_DIR}/assets/assets.qrc"
)
set_target_properties(test_ui_recorder_ai_settings_m5 PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)
target_link_libraries(test_ui_recorder_ai_settings_m5 PRIVATE
    swooframe_ui_settings
    swooframe_ui_workflows
    swooframe_ui_pin
    swooframe_ui_overlay
    swooframe_ui_toolbar
    swooframe_ui_foundation
    swooframe_fakes
    Qt6::Test
)
add_test(NAME UiRecorderAiSettingsM5Suite COMMAND test_ui_recorder_ai_settings_m5)
set_tests_properties(UiRecorderAiSettingsM5Suite PROPERTIES
    LABELS "ui;m5"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
