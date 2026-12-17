if(TARGET GTest::gtest AND TARGET swooframe_core_translate)
    add_executable(test_translate_a7 main.cpp translation_service_tests.cpp translation_protocol_tests.cpp)
    target_link_libraries(test_translate_a7 PRIVATE swooframe_core_translate GTest::gtest Qt6::Gui Qt6::Network)
    include(GoogleTest)
    gtest_discover_tests(test_translate_a7 DISCOVERY_MODE PRE_TEST WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        PROPERTIES LABELS core ENVIRONMENT_MODIFICATION "SWOOFRAME_OCR_MODEL_DIR=set:${PROJECT_SOURCE_DIR}/runtime/models")
endif()
