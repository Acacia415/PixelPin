add_library(pixelpin_core_aitoolbox STATIC
    ai_toolbox_service.cpp
    table_structure_parser.cpp
    document_markdown_builder.cpp
    formula_recognition.cpp
    formula_latex_converter.cpp
    formula_svg.cpp
    zip_package.cpp
    openxml_xlsx_writer.cpp
    openxml_docx_tex_writer.cpp
)
target_link_libraries(pixelpin_core_aitoolbox PUBLIC pixelpin_contracts PRIVATE
    pixelpin_core_config pixelpin_core_ocr pixelpin_core_translate Qt6::Gui Qt6::Svg Qt6::Network)
