cmake_minimum_required(VERSION 3.16)

# --- Qt 5.12 MinGW configuration (from AGENTS.md) ---
set(FILEAUTO_QT_ROOT "D:/Qt/Qt5.12.0/5.12.0/mingw73_64" CACHE PATH "Qt 5.12 MinGW root")
set(CMAKE_CXX_COMPILER "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin/g++.exe" CACHE FILEPATH "C++ compiler")
set(CMAKE_MAKE_PROGRAM "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin/mingw32-make.exe" CACHE FILEPATH "Build tool")

project(FileAuto LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# --- Qt 5.12 MinGW configuration (from AGENTS.md) ---
set(FILEAUTO_QT_ROOT "D:/Qt/Qt5.12.0/5.12.0/mingw73_64" CACHE PATH "Qt 5.12 MinGW root")
set(CMAKE_CXX_COMPILER "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin/g++.exe" CACHE FILEPATH "C++ compiler")
set(CMAKE_MAKE_PROGRAM "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin/mingw32-make.exe" CACHE FILEPATH "Build tool")
if(FILEAUTO_QT_ROOT)
    list(APPEND CMAKE_PREFIX_PATH "${FILEAUTO_QT_ROOT}")
endif()

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Network Sql Widgets)

function(fileauto_deploy_qt target_name)
    if(NOT WIN32)
        return()
    endif()

    foreach(QT_MODULE Core Network Sql Widgets)
        if(TARGET Qt5::${QT_MODULE})
            get_target_property(QT_DLL Qt5::${QT_MODULE} IMPORTED_LOCATION_RELEASE)
            if(NOT QT_DLL)
                get_target_property(QT_DLL Qt5::${QT_MODULE} IMPORTED_LOCATION)
            endif()
            if(QT_DLL)
                add_custom_command(TARGET ${target_name} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${QT_DLL}"
                        "$<TARGET_FILE_DIR:${target_name}>"
                )
            endif()
        endif()
    endforeach()

    if(FILEAUTO_QT_ROOT)
        set(QT_PLATFORMS_DIR "${FILEAUTO_QT_ROOT}/plugins/platforms")
        set(QT_SQLDRIVERS_DIR "${FILEAUTO_QT_ROOT}/plugins/sqldrivers")
        if(EXISTS "${QT_PLATFORMS_DIR}/qwindows.dll")
            add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory
                    "$<TARGET_FILE_DIR:${target_name}>/platforms"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${QT_PLATFORMS_DIR}/qwindows.dll"
                    "$<TARGET_FILE_DIR:${target_name}>/platforms/qwindows.dll"
            )
        endif()
        if(EXISTS "${QT_SQLDRIVERS_DIR}/qsqlmysql.dll")
            add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E make_directory
                    "$<TARGET_FILE_DIR:${target_name}>/sqldrivers"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${QT_SQLDRIVERS_DIR}/qsqlmysql.dll"
                    "$<TARGET_FILE_DIR:${target_name}>/sqldrivers/qsqlmysql.dll"
            )
        endif()
    endif()
endfunction()

add_subdirectory(common)
add_subdirectory(FileAutoServer)
add_subdirectory(FileAutoClient)
