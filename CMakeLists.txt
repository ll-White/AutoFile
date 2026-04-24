cmake_minimum_required(VERSION 3.16)

project(FileAuto LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

set(FILEAUTO_QT_ROOT "D:/Qt/Qt5.12.0/5.12.0/mingw73_64" CACHE PATH "Qt 5.12 MinGW root")
list(APPEND CMAKE_PREFIX_PATH "${FILEAUTO_QT_ROOT}")

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Network Sql)

add_subdirectory(common)
add_subdirectory(FileAutoServer)
add_subdirectory(FileAutoClient)
