## description: QtLLM file toolbox (convert_image, create_pdf, read_zip/create_zip, read_pdf): compiles the bundled miniz into QtLLM and links the Qt module Pdf when it is installed. Nothing is downloaded.
##
##   QTLLM_TOOLBOX_FILES=ON  (default)  core/src/3rdparty/miniz and
##                                      core/src/FileToolbox*.cpp are compiled;
##                                      QTLLM_HAS_FILE_TOOLBOX is 1. If QtPdf is
##                                      found it is linked and QTLLM_HAS_PDF_READ
##                                      is 1, otherwise 0 (no read_pdf).
##   QTLLM_TOOLBOX_FILES=OFF            no miniz, no QtPdf; both macros are 0.
##
##   cmake --preset x64-Debug -DQTLLM_TOOLBOX_FILES=OFF
##
## Both macros are PUBLIC compile definitions of the QtLLM targets (see
## core/CMakeLists.txt USER_SECTION 3), so the library and its consumers see them.

option(QTLLM_TOOLBOX_FILES "Build QtLLM with the file toolbox (images, PDF, zip); compiles the bundled miniz, links QtPdf when installed" ON)

set(QTLLM_HAS_FILE_TOOLBOX 0)
set(QTLLM_HAS_PDF_READ 0)

function(dep LIBRARY_MACRO_NAME SHARED_LIB STATIC_LIB STATIC_PROFILE_LIB INCLUDE_PATHS)
    if(NOT ${QT_PACKAGE_NAME}Pdf_FOUND)
        message(STATUS "QtLLM file toolbox: ON, ${QT_PACKAGE_NAME}Pdf not found, read_pdf is left out")
        return()
    endif()

    set(_pdf ${QT_PACKAGE_NAME}::Pdf)
    set(${SHARED_LIB} "${${SHARED_LIB}};${_pdf}" PARENT_SCOPE)
    set(${STATIC_LIB} "${${STATIC_LIB}};${_pdf}" PARENT_SCOPE)
    set(${STATIC_PROFILE_LIB} "${${STATIC_PROFILE_LIB}};${_pdf}" PARENT_SCOPE)
    set(QTLLM_HAS_PDF_READ 1 PARENT_SCOPE)
    message(STATUS "QtLLM file toolbox: ON, with read_pdf (${QT_PACKAGE_NAME}Pdf)")
endfunction()

if(QTLLM_TOOLBOX_FILES)
    set(QTLLM_HAS_FILE_TOOLBOX 1)
    ## At file scope, not inside dep(): the first load of Qt's config sets
    ## variables such as QT_DEFAULT_MAJOR_VERSION only in the calling scope,
    ## and qt_add_translation (core/CMakeLists.txt) needs them later.
    ## Core too: Qt5Config.cmake calls a Qt5Core function at its end and fails without it.
    find_package(${QT_PACKAGE_NAME} QUIET COMPONENTS Core Pdf)
    dep(DEPENDENCY_NAME_MACRO
        DEPENDENCIES_FOR_SHARED_LIB
        DEPENDENCIES_FOR_STATIC_LIB
        DEPENDENCIES_FOR_STATIC_PROFILE_LIB
        DEPENDENCIES_INCLUDE_PATHS)
else()
    message(STATUS "QtLLM file toolbox: OFF")
endif()
