add_executable(FileAutoClient
    main.cpp
    network/FaTcpClient.cpp
)

target_include_directories(FileAutoClient
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(FileAutoClient
    PRIVATE
        FileAutoCommon
        Qt5::Core
        Qt5::Network
)
