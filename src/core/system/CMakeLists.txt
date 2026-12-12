find_package(Qt6 REQUIRED COMPONENTS Gui Sql)

set(PIXELPIN_RELEASE_REPOSITORY "Acacia415/PixelPin" CACHE STRING "GitHub owner/repository for native releases")
if(NOT PIXELPIN_RELEASE_REPOSITORY MATCHES "^[A-Za-z0-9_-]+/[A-Za-z0-9_.-]+$")
    message(FATAL_ERROR "PIXELPIN_RELEASE_REPOSITORY must be a GitHub owner/repository")
endif()

add_library(pixelpin_core_system STATIC
    hkcu_integration.cpp
    pin_archive_store.cpp
    pin_archive_read.cpp
    pin_archive_database.cpp
    pin_archive_format.cpp
    screenshot_history_store.cpp
    release_updater.cpp
    release_metadata.cpp
    release_transport.cpp
    update_transaction.cpp
)
target_compile_definitions(pixelpin_core_system PRIVATE
    PIXELPIN_RELEASE_REPOSITORY="${PIXELPIN_RELEASE_REPOSITORY}" PIXELPIN_NATIVE_VERSION="${PROJECT_VERSION}")
target_link_libraries(pixelpin_core_system PUBLIC pixelpin_contracts
    PRIVATE pixelpin_core_config pixelpin_core_capture Qt6::Core Qt6::Gui Qt6::Sql Qt6::Network)
if(WIN32)
    target_link_libraries(pixelpin_core_system PRIVATE advapi32 shell32)
endif()
