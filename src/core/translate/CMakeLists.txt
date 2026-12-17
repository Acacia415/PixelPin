add_library(swooframe_core_translate STATIC
    translator_service.cpp
    proxy_http_client.cpp
    ai_sse_translator.cpp
    sse_response.cpp
    image_api_translators.cpp
    translation_cache.cpp
)
target_link_libraries(swooframe_core_translate PUBLIC swooframe_contracts PRIVATE swooframe_core_ocr Qt6::Gui Qt6::Network)
