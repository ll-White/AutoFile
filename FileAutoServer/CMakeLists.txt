add_executable(FileAutoServer
    src/main.cpp
    src/FaDatabaseConfig.h
    src/FaDatabaseInitializer.cpp
    src/FaDatabaseInitializer.h
    src/FaClientConnection.cpp
    src/FaClientConnection.h
    src/FaTcpServer.cpp
    src/FaTcpServer.h
    src/FaNodeRegistryService.cpp
    src/FaNodeRegistryService.h
    src/FaRepoService.cpp
    src/FaRepoService.h
    src/FaTransferTaskService.cpp
    src/FaTransferTaskService.h
)

file(MAKE_DIRECTORY
    "${CMAKE_CURRENT_SOURCE_DIR}/bin"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

set_target_properties(FileAutoServer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
)

foreach(CONFIG_TYPE DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    string(TOUPPER "${CONFIG_TYPE}" CONFIG_TYPE_UPPER)
    set_target_properties(FileAutoServer PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/lib"
        LIBRARY_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    )
endforeach()

target_include_directories(FileAutoServer
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(FileAutoServer
    PRIVATE
        FileAutoCommon
        Qt5::Core
        Qt5::Network
        Qt5::Sql
)

add_custom_command(TARGET FileAutoServer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/database.sql
        $<TARGET_FILE_DIR:FileAutoServer>/database.sql
)

fileauto_deploy_qt(FileAutoServer)
