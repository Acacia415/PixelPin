if(TARGET GTest::gtest AND TARGET swooframe_core_aitoolbox AND TARGET swooframe_core_system)
    add_executable(test_toolbox_a10 main.cpp toolbox_tests.cpp update_tests.cpp)
    target_include_directories(test_toolbox_a10 PRIVATE
        ${PROJECT_SOURCE_DIR}/src/core/aitoolbox ${PROJECT_SOURCE_DIR}/src/core/system)
    target_link_libraries(test_toolbox_a10 PRIVATE swooframe_core_aitoolbox swooframe_core_system
        swooframe_core_config GTest::gtest Qt6::Gui Qt6::Svg Qt6::Network)
    include(GoogleTest)
    gtest_discover_tests(test_toolbox_a10 DISCOVERY_MODE PRE_TEST WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        PROPERTIES LABELS core ENVIRONMENT_MODIFICATION "SWOOFRAME_OCR_MODEL_DIR=set:${PROJECT_SOURCE_DIR}/runtime/models")
endif()
