if(TARGET GTest::gtest AND TARGET swooframe_core_system AND TARGET swooframe_core_ocr)
    find_package(Qt6 REQUIRED COMPONENTS Sql)
    add_executable(test_native_m3 main.cpp archive_tests.cpp ocr_tests.cpp)
    target_link_libraries(test_native_m3 PRIVATE swooframe_core_system swooframe_core_capture swooframe_core_ocr
        GTest::gtest Qt6::Gui Qt6::Sql)
    include(GoogleTest)
    gtest_discover_tests(test_native_m3 DISCOVERY_MODE PRE_TEST WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        PROPERTIES LABELS core ENVIRONMENT_MODIFICATION "SWOOFRAME_OCR_MODEL_DIR=set:${PROJECT_SOURCE_DIR}/runtime/models")
endif()
