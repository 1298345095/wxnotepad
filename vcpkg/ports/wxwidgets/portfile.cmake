vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO wxWidgets/wxWidgets
    REF "v${VERSION}"
    SHA512 4f78d7f3d8a844614e6f8b47e1c0a2118e422209a6f98c4375b8caad37c1764470808197d07c1618ba3180997b64c0bf08c45bdca9a9537b56999b47885b56c2
    HEAD_REF master
    PATCHES
        install-layout.patch
        relocatable-wx-config.patch
        nanosvg-ext-depend.patch
        fix-libs-export.patch
        fix-pcre2.patch
        gtk3-link-libraries.patch
        sdl3.patch
        libsecret-link-dirs.patch
        wayland-static-xdg-shell.patch
)

vcpkg_check_features(
    OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        fonts   wxUSE_PRIVATE_FONTS
        media   wxUSE_MEDIACTRL
        secretstore wxUSE_SECRETSTORE
        sound   wxUSE_SOUND
        webview wxUSE_WEBVIEW
)

# Only use wxUSE_WEBVIEW_EDGE on Windows (webview2)
if(VCPKG_TARGET_IS_WINDOWS AND "webview" IN_LIST FEATURES)
    list(APPEND FEATURE_OPTIONS "-DwxUSE_WEBVIEW_EDGE=ON")
endif()

# Disable unused Linux tray/session-management integrations. The editor uses
# GIO StatusNotifierItem directly on Linux and does not probe X11 libSM.
if(VCPKG_TARGET_IS_LINUX)
    list(APPEND FEATURE_OPTIONS
        "-DwxUSE_APPINDICATOR=OFF"
        "-DwxUSE_TASKBARICON=OFF"
        "-DwxUSE_DETECT_SM=OFF"
    )
endif()

set(OPTIONS_RELEASE "")
if(NOT "debug-support" IN_LIST FEATURES)
    list(APPEND OPTIONS_RELEASE "-DwxBUILD_DEBUG_LEVEL=0")
endif()

set(OPTIONS "")
if(VCPKG_TARGET_IS_WINDOWS AND (VCPKG_TARGET_ARCHITECTURE STREQUAL "arm64" OR VCPKG_TARGET_ARCHITECTURE STREQUAL "arm"))
    list(APPEND OPTIONS
        -DwxUSE_STACKWALKER=OFF
    )
endif()

list(APPEND OPTIONS
    -DwxUSE_WEBREQUEST=OFF
    -DwxUSE_WEBREQUEST_CURL=OFF
    -DwxUSE_PROTOCOL=OFF
    -DwxUSE_PROTOCOL_HTTP=OFF
    -DwxUSE_PROTOCOL_FTP=OFF
    -DwxUSE_PROTOCOL_FILE=OFF
    -DwxUSE_URL=OFF
    -DwxUSE_FS_INET=OFF
)

# Prefer copies over symlinks for the wx-config / wxrc install artifacts.
# On Windows symlinks require admin; on any platform vcpkg expects real files
# in its install tree so downstream relocation works.
list(APPEND OPTIONS -DwxBUILD_INSTALL_USE_SYMLINK=OFF)

if(VCPKG_TARGET_IS_WINDOWS)
    if(VCPKG_CRT_LINKAGE STREQUAL "dynamic")
        list(APPEND OPTIONS -DwxBUILD_USE_STATIC_RUNTIME=OFF)
    else()
        list(APPEND OPTIONS -DwxBUILD_USE_STATIC_RUNTIME=ON)
    endif()
endif()

if(VCPKG_TARGET_IS_WINDOWS AND "webview" IN_LIST FEATURES AND VCPKG_LIBRARY_LINKAGE STREQUAL "static")
    list(APPEND OPTIONS -DwxUSE_WEBVIEW_EDGE_STATIC=ON)
endif()

vcpkg_find_acquire_program(PKGCONFIG)

# This may be set to ON by users in a custom triplet.
# The use of 'WXWIDGETS_USE_STD_CONTAINERS' (ON or OFF) is not API compatible
# which is why it must be set in a custom triplet rather than a port feature.
# For backwards compatibility, we also replace 'wxUSE_STL' (which no longer
# exists) with 'wxUSE_STD_STRING_CONV_IN_WXSTRING' which still exists and was
# set by `wxUSE_STL` previously.
if(NOT DEFINED WXWIDGETS_USE_STL)
    set(WXWIDGETS_USE_STL OFF)
endif()

if(NOT DEFINED WXWIDGETS_USE_STD_CONTAINERS)
    set(WXWIDGETS_USE_STD_CONTAINERS OFF)
endif()

# The editor uses its own document model and the original core's regex engine.
# Retain native printing, lists/trees, standard dialogs, sockets/IPC and all
# application art while disabling unused codecs, controls and sub-libraries on
# both Windows and Linux.
list(APPEND OPTIONS
    -DwxUSE_GRID=OFF
    -DwxUSE_DATAVIEWCTRL=OFF
    -DwxUSE_TREELISTCTRL=OFF
    -DwxUSE_DOC_VIEW_ARCHITECTURE=OFF
    -DwxUSE_MDI=OFF
    -DwxUSE_MDI_ARCHITECTURE=OFF
    -DwxUSE_GIF=OFF
    -DwxUSE_PCX=OFF
    -DwxUSE_TGA=OFF
    -DwxUSE_IFF=OFF
    -DwxUSE_PNM=OFF
    -DwxUSE_ANIMATIONCTRL=OFF
    -DwxUSE_CALENDARCTRL=OFF
    -DwxUSE_DATEPICKCTRL=OFF
    -DwxUSE_TIMEPICKCTRL=OFF
    -DwxUSE_FINDREPLDLG=OFF
    -DwxUSE_WIZARDDLG=OFF
    -DwxUSE_SPLASH=OFF
    -DwxUSE_JOYSTICK=OFF
    -DwxUSE_SEARCHCTRL=OFF
    -DwxUSE_RICHTOOLTIP=OFF
    # SVG file export is separate from NanoSVG artwork rasterization; AFM font
    # metrics are unused on both platforms.
    -DwxUSE_SVG=OFF
    -DwxUSE_AFM_FOR_POSTSCRIPT=OFF
    # The editor opens ordinary files. Keep streams and zlib for PNG artwork
    # and the compressed compatibility tables.
    -DwxUSE_ZIPSTREAM=OFF
    -DwxUSE_TARSTREAM=OFF
    -DwxUSE_ARCHIVE_STREAMS=OFF
    -DwxUSE_FS_ARCHIVE=OFF
    -DwxUSE_FS_ZIP=OFF
    # Disable unused independent wxWidgets sub-libraries on all platforms.
    -DwxUSE_OPENGL=OFF
    -DwxUSE_AUI=OFF
    -DwxUSE_HTML=OFF
    -DwxUSE_WXHTML_HELP=OFF
    -DwxUSE_PROPGRID=OFF
    -DwxUSE_RIBBON=OFF
    -DwxUSE_RICHTEXT=OFF
    -DwxUSE_XRC=OFF
    -DwxUSE_XML=OFF
    -DwxUSE_DEBUGREPORT=OFF
)

# wxGTK's wxNativePrintFactory still references wxPostScript* classes before
# wxGtkPrintFactory registers itself, so keep wxUSE_POSTSCRIPT enabled on Linux.
if(VCPKG_TARGET_IS_WINDOWS)
    list(APPEND OPTIONS
        -DwxUSE_ACTIVEX=OFF
        -DwxUSE_POSTSCRIPT=OFF
        -DwxUSE_POSTSCRIPT_ARCHITECTURE_IN_MSW=OFF
    )
endif()

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        ${FEATURE_OPTIONS}
        -DwxUSE_STC=OFF
        -DwxUSE_REGEX=OFF
        -DwxUSE_ZLIB=sys
        -DwxUSE_EXPAT=OFF
        -DwxUSE_LIBJPEG=OFF
        -DwxUSE_LIBPNG=sys
        -DwxUSE_LIBTIFF=OFF
        -DwxUSE_NANOSVG=sys
        -DwxUSE_LIBWEBP=OFF
        -DwxUSE_LIBGNOMEVFS=OFF
        -DwxUSE_LIBNOTIFY=OFF
        -DwxUSE_STD_STRING_CONV_IN_WXSTRING=${WXWIDGETS_USE_STL}
        -DwxUSE_STD_CONTAINERS=${WXWIDGETS_USE_STD_CONTAINERS}
        -DwxUSE_UIACTIONSIMULATOR=OFF
        -DCMAKE_DISABLE_FIND_PACKAGE_GSPELL=ON
        -DCMAKE_DISABLE_FIND_PACKAGE_MSPACK=ON
        -DwxBUILD_INSTALL_RUNTIME_DIR:PATH=bin
        ${OPTIONS}
        "-DPKG_CONFIG_EXECUTABLE=${PKGCONFIG}"
        # The minimum cmake version requirement for Cotire is 2.8.12.
        # however, we need to declare that the minimum cmake version requirement is at least 3.1 to use CMAKE_PREFIX_PATH as the path to find .pc.
        -DPKG_CONFIG_USE_CMAKE_PREFIX_PATH=ON
    OPTIONS_RELEASE
        ${OPTIONS_RELEASE}
    MAYBE_UNUSED_VARIABLES
        CMAKE_DISABLE_FIND_PACKAGE_GSPELL
        CMAKE_DISABLE_FIND_PACKAGE_MSPACK
        PKG_CONFIG_EXECUTABLE
        PKG_CONFIG_USE_CMAKE_PREFIX_PATH
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/wxWidgets-3.4)

# The CMake export is not ready for use: It lacks a config file.
file(REMOVE_RECURSE
    ${CURRENT_PACKAGES_DIR}/lib/cmake
    ${CURRENT_PACKAGES_DIR}/debug/lib/cmake
)

if(NOT VCPKG_TARGET_IS_WINDOWS)
    file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/tools/${PORT}")
    file(RENAME "${CURRENT_PACKAGES_DIR}/bin/wx-config" "${CURRENT_PACKAGES_DIR}/tools/${PORT}/wx-config")
    if(NOT VCPKG_BUILD_TYPE)
        file(MAKE_DIRECTORY "${CURRENT_PACKAGES_DIR}/tools/${PORT}/debug")
        file(RENAME "${CURRENT_PACKAGES_DIR}/debug/bin/wx-config" "${CURRENT_PACKAGES_DIR}/tools/${PORT}/debug/wx-config")
    endif()
endif()
set(tools "")
foreach(tool IN ITEMS wxrc wxrc-3.4)
    if(EXISTS "${CURRENT_PACKAGES_DIR}/bin/${tool}${VCPKG_TARGET_EXECUTABLE_SUFFIX}")
        list(APPEND tools "${tool}")
    endif()
endforeach()
if(tools)
    vcpkg_copy_tools(TOOL_NAMES ${tools} AUTO_CLEAN)
elseif(VCPKG_LIBRARY_LINKAGE STREQUAL "static" OR NOT VCPKG_TARGET_IS_WINDOWS)
    file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/bin" "${CURRENT_PACKAGES_DIR}/debug/bin")
endif()

# do the copy pdbs now after the dlls got moved to the expected /bin folder above
vcpkg_copy_pdbs()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/include/msvc")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/lib/mswu")
if(VCPKG_BUILD_TYPE STREQUAL "release")
    file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/lib/mswud")
endif()

file(GLOB_RECURSE INCLUDES "${CURRENT_PACKAGES_DIR}/include/*.h")
if(EXISTS "${CURRENT_PACKAGES_DIR}/lib/mswu/wx/setup.h")
    list(APPEND INCLUDES "${CURRENT_PACKAGES_DIR}/lib/mswu/wx/setup.h")
endif()
if(EXISTS "${CURRENT_PACKAGES_DIR}/debug/lib/mswud/wx/setup.h")
    list(APPEND INCLUDES "${CURRENT_PACKAGES_DIR}/debug/lib/mswud/wx/setup.h")
endif()
foreach(INC IN LISTS INCLUDES)
    file(READ "${INC}" _contents)
    if(VCPKG_LIBRARY_LINKAGE STREQUAL "static")
        string(REPLACE "defined(WXUSINGDLL)" "0" _contents "${_contents}")
    else()
        string(REPLACE "defined(WXUSINGDLL)" "1" _contents "${_contents}")
    endif()
    # Remove install prefix from setup.h to ensure package is relocatable
    string(REGEX REPLACE "\n#define wxINSTALL_PREFIX [^\n]*" "\n#define wxINSTALL_PREFIX \"\"" _contents "${_contents}")
    file(WRITE "${INC}" "${_contents}")
endforeach()

if(NOT EXISTS "${CURRENT_PACKAGES_DIR}/include/wx/setup.h")
    file(GLOB_RECURSE WX_SETUP_H_FILES_DBG "${CURRENT_PACKAGES_DIR}/debug/lib/*.h")
    file(GLOB_RECURSE WX_SETUP_H_FILES_REL "${CURRENT_PACKAGES_DIR}/lib/*.h")

    if(NOT DEFINED VCPKG_BUILD_TYPE OR VCPKG_BUILD_TYPE STREQUAL "release")
        vcpkg_replace_string("${WX_SETUP_H_FILES_REL}" "${CURRENT_PACKAGES_DIR}" "" IGNORE_UNCHANGED)

        string(REPLACE "${CURRENT_PACKAGES_DIR}/lib/" "" WX_SETUP_H_FILES_REL "${WX_SETUP_H_FILES_REL}")
        string(REPLACE "/setup.h" "" WX_SETUP_H_REL_RELATIVE "${WX_SETUP_H_FILES_REL}")
    endif()
    if(NOT DEFINED VCPKG_BUILD_TYPE OR VCPKG_BUILD_TYPE STREQUAL "debug")
        vcpkg_replace_string("${WX_SETUP_H_FILES_DBG}" "${CURRENT_PACKAGES_DIR}" "" IGNORE_UNCHANGED)

        string(REPLACE "${CURRENT_PACKAGES_DIR}/debug/lib/" "" WX_SETUP_H_FILES_DBG "${WX_SETUP_H_FILES_DBG}")
        string(REPLACE "/setup.h" "" WX_SETUP_H_DBG_RELATIVE "${WX_SETUP_H_FILES_DBG}")
    endif()

    configure_file("${CMAKE_CURRENT_LIST_DIR}/setup.h.in" "${CURRENT_PACKAGES_DIR}/include/wx/setup.h" @ONLY)
endif()

file(GLOB configs LIST_DIRECTORIES false "${CURRENT_PACKAGES_DIR}/lib/wx/config/*" "${CURRENT_PACKAGES_DIR}/tools/${PORT}/wx-config")
foreach(config IN LISTS configs)
    vcpkg_replace_string("${config}" "${CURRENT_INSTALLED_DIR}" [[${prefix}]])
endforeach()
file(GLOB configs LIST_DIRECTORIES false "${CURRENT_PACKAGES_DIR}/debug/lib/wx/config/*" "${CURRENT_PACKAGES_DIR}/tools/${PORT}/debug/wx-config")
foreach(config IN LISTS configs)
    vcpkg_replace_string("${config}" "${CURRENT_INSTALLED_DIR}/debug" [[${prefix}]])
endforeach()

# wxWidgets 3.4.0's wx_get_dependencies (build/cmake/config.cmake) leaks raw
# CMake target names into wx-config's LIBS for imported deps that lack an
# IMPORTED_LOCATION (i.e. vcpkg's header-only NanoSVG), producing entries like
# "-lNanoSVG::nanosvg" that later trip target_link_libraries in downstream
# projects. Strip those; vcpkg-cmake-wrapper.cmake re-adds the real
# NanoSVG::nanosvg{,rast} targets for static builds (see wxWidgets/wxWidgets#23373).
file(GLOB all_configs LIST_DIRECTORIES false
    "${CURRENT_PACKAGES_DIR}/lib/wx/config/*"
    "${CURRENT_PACKAGES_DIR}/debug/lib/wx/config/*"
    "${CURRENT_PACKAGES_DIR}/tools/${PORT}/wx-config"
    "${CURRENT_PACKAGES_DIR}/tools/${PORT}/debug/wx-config")
foreach(config IN LISTS all_configs)
    file(READ "${config}" _cfg)
    string(REGEX REPLACE "-l[A-Za-z0-9_+.-]+::[A-Za-z0-9_+.-]+ *" "" _cfg "${_cfg}")
    file(WRITE "${config}" "${_cfg}")
endforeach()

# For CMake multi-config in connection with wrapper
if(EXISTS "${CURRENT_PACKAGES_DIR}/debug/lib/mswud/wx/setup.h")
    file(INSTALL "${CURRENT_PACKAGES_DIR}/debug/lib/mswud/wx/setup.h"
        DESTINATION "${CURRENT_PACKAGES_DIR}/lib/mswud/wx"
    )
endif()

if(NOT "debug-support" IN_LIST FEATURES)
    if(VCPKG_TARGET_IS_WINDOWS)
        vcpkg_replace_string("${CURRENT_PACKAGES_DIR}/include/wx/debug.h" "#define wxDEBUG_LEVEL 1" "#define wxDEBUG_LEVEL 0")
    else()
        vcpkg_replace_string("${CURRENT_PACKAGES_DIR}/include/wx-3.4/wx/debug.h" "#define wxDEBUG_LEVEL 1" "#define wxDEBUG_LEVEL 0")
    endif()
endif()

if("example" IN_LIST FEATURES)
    file(INSTALL
        "${CMAKE_CURRENT_LIST_DIR}/example/CMakeLists.txt"
        "${SOURCE_PATH}/samples/popup/popup.cpp"
        "${SOURCE_PATH}/samples/sample.xpm"
        DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}/example"
    )
    vcpkg_replace_string("${CURRENT_PACKAGES_DIR}/share/${PORT}/example/popup.cpp" "../sample.xpm" "sample.xpm")
endif()

configure_file("${CMAKE_CURRENT_LIST_DIR}/vcpkg-cmake-wrapper.cmake" "${CURRENT_PACKAGES_DIR}/share/${PORT}/vcpkg-cmake-wrapper.cmake" @ONLY)

file(REMOVE "${CURRENT_PACKAGES_DIR}/wxwidgets.props")
file(REMOVE "${CURRENT_PACKAGES_DIR}/debug/wxwidgets.props")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/build")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/build")
file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/share")

file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(
    FILE_LIST
        "${SOURCE_PATH}/docs/licence.txt"
)
