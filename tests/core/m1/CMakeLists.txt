if(TARGET GTest::gtest AND TARGET swooframe_core_config AND TARGET swooframe_core_system
   AND TARGET swooframe_core_capture AND TARGET swooframe_core_input)
    add_executable(test_native_m1 main.cpp settings_tests.cpp legacy_migration_tests.cpp capture_tests.cpp input_tests.cpp)
    target_include_directories(test_native_m1 PRIVATE ${PROJECT_SOURCE_DIR}/src/core/system)
    target_link_libraries(test_native_m1 PRIVATE swooframe_core_config swooframe_core_system
        swooframe_core_capture swooframe_core_input GTest::gtest Qt6::Gui)
    if(WIN32)
        target_link_libraries(test_native_m1 PRIVATE shell32 ole32)
    endif()
    target_compile_definitions(test_native_m1 PRIVATE
        SWOOFRAME_DEFAULTS_FILE="${PROJECT_SOURCE_DIR}/config/defaults.json")
    include(GoogleTest)
    gtest_discover_tests(test_native_m1 DISCOVERY_MODE PRE_TEST
        PROPERTIES LABELS core ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
