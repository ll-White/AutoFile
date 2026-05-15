cmake_minimum_required(VERSION 3.16)

# 本机 CLI 环境默认路径；可通过 CMake 缓存变量覆盖。
set(FILEAUTO_QT_ROOT "D:/Qt/Qt5.12.0/5.12.0/mingw73_64" CACHE PATH "Qt 5.12 MinGW root")
set(CMAKE_CXX_COMPILER "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin/g++.exe" CACHE FILEPATH "C++ compiler")
set(CMAKE_MAKE_PROGRAM "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin/mingw32-make.exe" CACHE FILEPATH "Build tool")

project(FileAuto LANGUAGES CXX)

# 统一输出目录：根目录下的 bin
set(FILEAUTO_BIN_DIR "${CMAKE_SOURCE_DIR}/bin")
file(MAKE_DIRECTORY "${FILEAUTO_BIN_DIR}")

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(FILEAUTO_QT_ROOT)
    list(APPEND CMAKE_PREFIX_PATH "${FILEAUTO_QT_ROOT}")
endif()

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Network Sql Widgets)

function(fileauto_deploy_qt target_name)
    if(NOT WIN32 OR NOT FILEAUTO_QT_ROOT)
        return()
    endif()

    # 所需 Qt 模块
    set(QT_DLL_MODULES Core Network Sql Widgets)

    # 复制每个模块的 Release 和 Debug DLL
    foreach(QT_MODULE ${QT_DLL_MODULES})
        foreach(QT_CONFIG RELEASE DEBUG)
            string(TOLOWER "${QT_CONFIG}" qt_config_lower)

            if(QT_CONFIG STREQUAL "RELEASE")
                set(QT_LIB_NAME "Qt5${QT_MODULE}")
            else()
                set(QT_LIB_NAME "Qt5${QT_MODULE}d")
            endif()

            set(QT_BIN_DIR "${FILEAUTO_QT_ROOT}/bin")
            set(QT_DLL_PATH "${QT_BIN_DIR}/${QT_LIB_NAME}.dll")

            if(EXISTS "${QT_DLL_PATH}")
                add_custom_command(TARGET ${target_name} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${QT_DLL_PATH}"
                        "${FILEAUTO_BIN_DIR}/${QT_LIB_NAME}.dll"
                )
            endif()
        endforeach()
    endforeach()

    # MinGW 运行时 DLL
    set(MINGW_BIN "D:/Qt/Qt5.12.0/Tools/mingw730_64/bin")
    set(MINGW_RUNTIME_DLLS
        libgcc_s_seh-1.dll
        libstdc++-6.dll
        libwinpthread-1.dll
    )
    foreach(DLL_NAME ${MINGW_RUNTIME_DLLS})
        if(EXISTS "${MINGW_BIN}/${DLL_NAME}")
            add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${MINGW_BIN}/${DLL_NAME}"
                    "${FILEAUTO_BIN_DIR}/${DLL_NAME}"
            )
        endif()
    endforeach()

    # Qt 平台插件
    set(QT_PLATFORMS_DIR "${FILEAUTO_QT_ROOT}/plugins/platforms")
    if(EXISTS "${QT_PLATFORMS_DIR}/qwindows.dll")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${FILEAUTO_BIN_DIR}/platforms"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${QT_PLATFORMS_DIR}/qwindows.dll"
                "${FILEAUTO_BIN_DIR}/platforms/qwindows.dll"
        )
    endif()
    if(EXISTS "${QT_PLATFORMS_DIR}/qwindowsd.dll")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${FILEAUTO_BIN_DIR}/platforms"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${QT_PLATFORMS_DIR}/qwindowsd.dll"
                "${FILEAUTO_BIN_DIR}/platforms/qwindowsd.dll"
        )
    endif()

    # MySQL 驱动插件
    set(QT_SQLDRIVERS_DIR "${FILEAUTO_QT_ROOT}/plugins/sqldrivers")
    if(EXISTS "${QT_SQLDRIVERS_DIR}/qsqlmysql.dll")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${FILEAUTO_BIN_DIR}/sqldrivers"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${QT_SQLDRIVERS_DIR}/qsqlmysql.dll"
                "${FILEAUTO_BIN_DIR}/sqldrivers/qsqlmysql.dll"
        )
    endif()
    if(EXISTS "${QT_SQLDRIVERS_DIR}/qsqlmysqld.dll")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory
                "${FILEAUTO_BIN_DIR}/sqldrivers"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${QT_SQLDRIVERS_DIR}/qsqlmysqld.dll"
                "${FILEAUTO_BIN_DIR}/sqldrivers/qsqlmysqld.dll"
        )
    endif()

    # 其他 Qt 依赖 DLL（libEGL、libGLESv2、d3dcompiler_47、opengl32sw 等）
    set(QT_EXTRA_DLLS
        libEGL.dll
        libGLESv2.dll
        d3dcompiler_47.dll
    )
    foreach(DLL_NAME ${QT_EXTRA_DLLS})
        if(EXISTS "${QT_BIN_DIR}/${DLL_NAME}")
            add_custom_command(TARGET ${target_name} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${QT_BIN_DIR}/${DLL_NAME}"
                    "${FILEAUTO_BIN_DIR}/${DLL_NAME}"
            )
        endif()
    endforeach()

    # libmysql.dll
    if(EXISTS "${MINGW_BIN}/libmysql.dll")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MINGW_BIN}/libmysql.dll"
                "${FILEAUTO_BIN_DIR}/libmysql.dll"
        )
    endif()
    # 也可能在 Qt bin 下
    if(EXISTS "${QT_BIN_DIR}/libmysql.dll")
        add_custom_command(TARGET ${target_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${QT_BIN_DIR}/libmysql.dll"
                "${FILEAUTO_BIN_DIR}/libmysql.dll"
        )
    endif()
endfunction()

add_subdirectory(common)
add_subdirectory(FileAutoServer)
add_subdirectory(FileAutoClient)
