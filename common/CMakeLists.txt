add_library(FileAutoCommon STATIC
    log/FaLogger.cpp
    protocol/FaJsonUtil.cpp
    protocol/FaProtocolTypes.cpp
    protocol/FaRequestId.cpp
)

target_include_directories(FileAutoCommon
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(FileAutoCommon
    PUBLIC
        Qt5::Core
        Qt5::Network
        Qt5::Sql
)
