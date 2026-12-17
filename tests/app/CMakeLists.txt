if(TARGET GTest::gtest_main)
    add_executable(test_contracts_and_fakes
        test_contracts_and_fakes.cpp
    )
    target_link_libraries(test_contracts_and_fakes PRIVATE
        swooframe_contracts
        swooframe_fakes
        GTest::gtest_main
    )
    add_test(NAME ContractsAndFakesSuite COMMAND test_contracts_and_fakes)
    set_tests_properties(ContractsAndFakesSuite PROPERTIES LABELS "contracts;core;smoke")
endif()

add_executable(test_app_tray_smoke
    test_app_tray_smoke.cpp
)
set_target_properties(test_app_tray_smoke PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_tray_smoke PRIVATE
    swooframe_app_shell
    Qt6::Test
)
add_test(NAME AppTrayOffscreenSmoke COMMAND test_app_tray_smoke)
set_tests_properties(AppTrayOffscreenSmoke PROPERTIES
    LABELS "app;ui;smoke"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(test_app_pin_payload test_app_pin_payload.cpp)
set_target_properties(test_app_pin_payload PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_pin_payload PRIVATE swooframe_app_shell Qt6::Test)
add_test(NAME AppPinPayloadSuite COMMAND test_app_pin_payload)
set_tests_properties(AppPinPayloadSuite PROPERTIES LABELS "app;ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_app_auto_save test_app_auto_save.cpp)
set_target_properties(test_app_auto_save PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_auto_save PRIVATE swooframe_app_shell Qt6::Test)
add_test(NAME AppAutoSaveSuite COMMAND test_app_auto_save)
set_tests_properties(AppAutoSaveSuite PROPERTIES LABELS "app;ui;m3" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_m6_end_to_end_integration
    test_m6_end_to_end_integration.cpp
)
set_target_properties(test_m6_end_to_end_integration PROPERTIES AUTOMOC ON)
target_compile_definitions(test_m6_end_to_end_integration PRIVATE
    "SWOOFRAME_SOURCE_ROOT=\"${CMAKE_SOURCE_DIR}\""
)
target_link_libraries(test_m6_end_to_end_integration PRIVATE
    swooframe_app_shell
    Qt6::Test
)
add_test(NAME M6EndToEndIntegrationSuite COMMAND test_m6_end_to_end_integration)
set_tests_properties(M6EndToEndIntegrationSuite PROPERTIES
    LABELS "app;core;ui;m6"
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)


add_executable(test_app_capture_compatibility test_app_capture_compatibility.cpp)
set_target_properties(test_app_capture_compatibility PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_capture_compatibility PRIVATE swooframe_app_shell Qt6::Test)
add_test(NAME AppCaptureCompatibilitySuite COMMAND test_app_capture_compatibility)
set_tests_properties(AppCaptureCompatibilitySuite PROPERTIES LABELS "app;ui;m1" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

if(TARGET swooframe_core_config AND NOT SWOOFRAME_USE_FAKE_CORE STREQUAL "ON")
    add_executable(test_app_settings_persistence test_app_settings_persistence.cpp)
    set_target_properties(test_app_settings_persistence PROPERTIES AUTOMOC ON)
    target_link_libraries(test_app_settings_persistence PRIVATE swooframe_app_shell Qt6::Test)
    add_test(NAME AppSettingsPersistenceSuite COMMAND test_app_settings_persistence)
    set_tests_properties(AppSettingsPersistenceSuite PROPERTIES LABELS "app;ui;m5" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

add_executable(test_app_translation_compatibility test_app_translation_compatibility.cpp)
set_target_properties(test_app_translation_compatibility PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_translation_compatibility PRIVATE swooframe_app_shell Qt6::Test)
add_test(NAME AppTranslationCompatibilitySuite COMMAND test_app_translation_compatibility)
set_tests_properties(AppTranslationCompatibilitySuite PROPERTIES LABELS "app;ui;m4" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_app_release_updates test_app_release_updates.cpp)
set_target_properties(test_app_release_updates PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_release_updates PRIVATE swooframe_app_shell Qt6::Test)
add_test(NAME AppReleaseUpdatesSuite COMMAND test_app_release_updates)
set_tests_properties(AppReleaseUpdatesSuite PROPERTIES LABELS "app;ui;release" ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_app_crash_diagnostics test_app_crash_diagnostics.cpp)
set_target_properties(test_app_crash_diagnostics PROPERTIES AUTOMOC ON)
target_link_libraries(test_app_crash_diagnostics PRIVATE swooframe_app_shell Qt6::Test)
add_test(NAME AppCrashDiagnosticsSuite COMMAND test_app_crash_diagnostics)
set_tests_properties(AppCrashDiagnosticsSuite PROPERTIES LABELS "app;release")

if(TARGET Swooframe)
    add_test(NAME SwooframeExeSmokeSelfCheck COMMAND $<TARGET_FILE:Swooframe> --smoke-selfcheck)
    set_tests_properties(SwooframeExeSmokeSelfCheck PROPERTIES
        LABELS "app;ui;smoke"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
    add_test(NAME SwooframeExeAutorunSyncCheck COMMAND $<TARGET_FILE:Swooframe> --internal-sync-installer-autorun)
    set_tests_properties(SwooframeExeAutorunSyncCheck PROPERTIES
        LABELS "app;smoke"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()
