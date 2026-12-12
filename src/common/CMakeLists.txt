add_library(pixelpin_save_templates STATIC save_filename_template.cpp)
target_include_directories(pixelpin_save_templates PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(pixelpin_save_templates PUBLIC Qt6::Core)

add_library(pixelpin_ocr_text STATIC ocr_text_format.cpp)
target_include_directories(pixelpin_ocr_text PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(pixelpin_ocr_text PUBLIC Qt6::Core)
