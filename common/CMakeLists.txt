add_library(FileAutoCommon STATIC
    config/FaConfigFile.cpp
    log/FaLogger.cpp
    protocol/FaBinaryFrameCodec.cpp
    protocol/FaJsonUtil.cpp
    protocol/FaProtocolTypes.cpp
    protocol/FaRequestId.cpp
)

set_target_properties(FileAutoCommon PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
)

foreach(CONFIG_TYPE DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    string(TOUPPER "${CONFIG_TYPE}" CONFIG_TYPE_UPPER)
    set_target_properties(FileAutoCommon PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/lib"
        LIBRARY_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    )
endforeach()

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
