add_executable(FileAutoServer
    main.cpp
    database/FaDatabaseInitializer.cpp
    network/FaClientConnection.cpp
    network/FaTcpServer.cpp
    service/FaNodeRegistryService.cpp
    service/FaRepoService.cpp
    service/FaTransferTaskService.cpp
)

target_include_directories(FileAutoServer
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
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
