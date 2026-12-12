add_library(pixelpin_core_aitoolbox STATIC
    ai_toolbox_service.cpp
    ai_toolbox_vision.cpp
    table_structure_parser.cpp
    document_markdown_builder.cpp
    formula_recognition.cpp
    zip_package.cpp
    openxml_xlsx_writer.cpp
    openxml_docx_tex_writer.cpp
)
target_link_libraries(pixelpin_core_aitoolbox PUBLIC pixelpin_contracts pixelpin_formula PRIVATE
    pixelpin_core_config pixelpin_core_ocr pixelpin_core_translate Qt6::Gui Qt6::Network)
