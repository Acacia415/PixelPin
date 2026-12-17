find_package(Qt6 REQUIRED COMPONENTS Gui Sql)

set(SWOOFRAME_RELEASE_REPOSITORY "Acacia415/Swooframe" CACHE STRING "GitHub owner/repository for native releases")
if(NOT SWOOFRAME_RELEASE_REPOSITORY MATCHES "^[A-Za-z0-9_-]+/[A-Za-z0-9_.-]+$")
    message(FATAL_ERROR "SWOOFRAME_RELEASE_REPOSITORY must be a GitHub owner/repository")
endif()

add_library(swooframe_core_system STATIC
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
target_compile_definitions(swooframe_core_system PRIVATE
    SWOOFRAME_RELEASE_REPOSITORY="${SWOOFRAME_RELEASE_REPOSITORY}" SWOOFRAME_NATIVE_VERSION="${PROJECT_VERSION}")
target_link_libraries(swooframe_core_system PUBLIC swooframe_contracts
    PRIVATE swooframe_core_config swooframe_core_capture Qt6::Core Qt6::Gui Qt6::Sql Qt6::Network)
if(WIN32)
    target_link_libraries(swooframe_core_system PRIVATE advapi32 shell32)
endif()
