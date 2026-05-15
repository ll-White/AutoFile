add_executable(FileAutoClient
    src/main.cpp
    src/FaClientMainWindow.cpp
    src/FaClientMainWindow.h
    src/FaTcpClient.cpp
    src/FaTcpClient.h
    src/FaTransferModel.cpp
    src/FaTransferModel.h
    src/FaConnectionBar.cpp
    src/FaConnectionBar.h
    src/FaFileListView.cpp
    src/FaFileListView.h
    src/FaFileBrowserPanel.cpp
    src/FaFileBrowserPanel.h
    src/FaTransferItemWidget.cpp
    src/FaTransferItemWidget.h
    src/FaTransferQueueWidget.cpp
    src/FaTransferQueueWidget.h
)

file(MAKE_DIRECTORY
    "${CMAKE_CURRENT_SOURCE_DIR}/bin"
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

set_target_properties(FileAutoClient PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/lib"
)

foreach(CONFIG_TYPE DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    string(TOUPPER "${CONFIG_TYPE}" CONFIG_TYPE_UPPER)
    set_target_properties(FileAutoClient PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_SOURCE_DIR}/bin"
        ARCHIVE_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/lib"
        LIBRARY_OUTPUT_DIRECTORY_${CONFIG_TYPE_UPPER} "${CMAKE_CURRENT_SOURCE_DIR}/lib"
    )
endforeach()

target_include_directories(FileAutoClient
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(FileAutoClient
    PRIVATE
        FileAutoCommon
        Qt5::Core
        Qt5::Network
        Qt5::Widgets
)

fileauto_deploy_qt(FileAutoClient)
