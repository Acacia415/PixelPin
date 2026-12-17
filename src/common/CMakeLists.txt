add_library(swooframe_save_templates STATIC save_filename_template.cpp)
target_include_directories(swooframe_save_templates PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(swooframe_save_templates PUBLIC Qt6::Core)

add_library(swooframe_ocr_text STATIC ocr_text_format.cpp)
target_include_directories(swooframe_ocr_text PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(swooframe_ocr_text PUBLIC Qt6::Core)

add_library(swooframe_formula STATIC formula_latex_converter.cpp formula_svg.cpp)
target_include_directories(swooframe_formula PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(swooframe_formula PUBLIC swooframe_contracts Qt6::Core PRIVATE Qt6::Gui Qt6::Svg)
