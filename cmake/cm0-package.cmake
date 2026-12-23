#
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT
# Packaging and install layout for CardputerZero Debian builds.

include(GNUInstallDirs)

set(APP_DISPLAY_NAME "0lab" CACHE STRING "Human-readable application name used by launchers")
set(APP_DEBIAN_REVISION "rev75" CACHE STRING "Debian package revision/vendor suffix")
set(APP_DEBIAN_ARCHITECTURE "arm64" CACHE STRING "Debian package architecture")
set(APP_MAINTAINER "Aaron Reichow <areichow@gmail.com>" CACHE STRING "Debian package maintainer")
set(APP_PACKAGE_DESCRIPTION "Pocket music laboratory and polyphonic sequencer for CardputerZero" CACHE STRING "Debian package summary")
set(APP_INSTALL_SYSTEMD_SERVICE OFF CACHE BOOL "Install a systemd service file for embedded deployments")

set(APP_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/package")
configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/templates/app.desktop.in"
    "${APP_GENERATED_DIR}/${PROJECT_NAME}.desktop"
    @ONLY
)

if(APP_INSTALL_SYSTEMD_SERVICE)
    configure_file(
        "${CMAKE_CURRENT_LIST_DIR}/templates/app.service.in"
        "${APP_GENERATED_DIR}/${PROJECT_NAME}.service"
        @ONLY
    )
endif()

install(TARGETS ${PROJECT_NAME}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/config/0lab.conf"
    DESTINATION "/etc"
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/audio/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/audio"
    PATTERN ".DS_Store" EXCLUDE
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/fonts"
    PATTERN ".DS_Store" EXCLUDE
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/images/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/images"
    PATTERN ".DS_Store" EXCLUDE
    PATTERN "template*.png" EXCLUDE
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/help.md"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}"
)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets/images/"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/APPLaunch/share/images"
    FILES_MATCHING
    PATTERN "0lab.png"
)

install(FILES "${APP_GENERATED_DIR}/${PROJECT_NAME}.desktop"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/APPLaunch/applications"
)

if(APP_INSTALL_SYSTEMD_SERVICE)
    install(FILES "${APP_GENERATED_DIR}/${PROJECT_NAME}.service"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/systemd/system"
    )
endif()

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/LICENSE.txt"
    DESTINATION "${CMAKE_INSTALL_DOCDIR}"
    RENAME "third-party-assets-license.txt"
)

install(FILES packaging/copyright DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(FILES HOTKEYS.md docs/THEMING.md docs/0lab-navigation-map.html docs/0lab-screen-layouts.html docs/track-workspace.md docs/zero-lv2-inventory.md docs/drum-models.md docs/external-io.md docs/rev12-build.md tests/probe-zero-io.sh DESTINATION "${CMAKE_INSTALL_DOCDIR}")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "0lab-license.txt")
install(FILES "${lvgl_SOURCE_DIR}/LICENCE.txt" DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "lvgl-license.txt")
if(fmt_SOURCE_DIR)
    install(FILES "${fmt_SOURCE_DIR}/LICENSE.rst" DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "fmt-license.txt")
endif()
install(FILES assets/fonts/dina/LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "dina-license.txt")
install(FILES assets/projects/timing-demo.zpoly assets/projects/groove-demo.zpoly assets/projects/arrangement-demo.zpoly assets/projects/filter-sweep.zpoly assets/projects/multitrack-demo.zpoly assets/projects/large-groove.zpoly assets/projects/external-16.zpoly assets/projects/mixed-32.zpoly
    DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/projects")
install(DIRECTORY assets/patches/dx7/ DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/patches/dx7"
    FILES_MATCHING PATTERN "*.syx")
install(FILES assets/patches/dx7/LICENSE.txt DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "dx7-banks-license.txt")
install(DIRECTORY assets/projects/templates/ DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/projects/templates")
install(FILES third_party/amy/LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "amy-license.txt")
install(FILES third_party/amy/README.md DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "amy-upstream.md")
install(FILES third_party/schwung-9w9/LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "9w9-license.txt")
install(FILES third_party/schwung-9w9/NOTICE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "9w9-notice.txt")
install(FILES third_party/schwung-9w9/UPSTREAM.md DESTINATION "${CMAKE_INSTALL_DOCDIR}/9w9")
install(DIRECTORY third_party/schwung-9w9/samples DESTINATION "${CMAKE_INSTALL_DATADIR}/${APP_NAME}/9w9")
install(FILES third_party/schwung-8w8/LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "8w8-license.txt")
install(FILES third_party/schwung-8w8/NOTICE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "8w8-notice.txt")
install(FILES third_party/schwung-8w8/UPSTREAM.md DESTINATION "${CMAKE_INSTALL_DOCDIR}/8w8")
install(FILES third_party/schwung-6w6/LICENSE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "6w6-license.txt")
install(FILES third_party/schwung-6w6/NOTICE DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "6w6-notice.txt")
install(FILES third_party/schwung-6w6/THIRD_PARTY.md third_party/schwung-6w6/UPSTREAM.md DESTINATION "${CMAKE_INSTALL_DOCDIR}/6w6")
install(FILES third_party/schwung-6w6/src/vendor/606/LICENSE.MIT DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "6w6-third-party-mit.txt")
if(NOT USE_DESKTOP)
    install(FILES "${miniaudio_SOURCE_DIR}/LICENSE" DESTINATION "${CMAKE_INSTALL_DOCDIR}" RENAME "miniaudio-license.txt")
endif()

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
set(CPACK_OUTPUT_FILE_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/dist")
set(CPACK_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_PACKAGE_VENDOR "${APP_MAINTAINER}")
set(CPACK_PACKAGE_CONTACT "${APP_MAINTAINER}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${APP_PACKAGE_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}_${PROJECT_VERSION}_${APP_DEBIAN_REVISION}_${APP_DEBIAN_ARCHITECTURE}")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/schwung-6w6/LICENSE")

set(CPACK_DEBIAN_PACKAGE_NAME "${PROJECT_NAME}")
set(CPACK_DEBIAN_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_DEBIAN_PACKAGE_RELEASE "${APP_DEBIAN_REVISION}")
set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE "${APP_DEBIAN_ARCHITECTURE}")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${APP_MAINTAINER}")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(APP_DEBIAN_DEPENDS "libc6, libstdc++6, libgcc-s1, libfreetype6, libpng16-16, libjpeg62-turbo, zlib1g")
if(NOT USE_DESKTOP)
    string(APPEND APP_DEBIAN_DEPENDS ", libpulse0, pulseaudio-utils, libasound2t64 | libasound2, liblilv-0-0")
endif()
if(FMT_INCLUDE_DIR AND FMT_LIBRARY)
    string(APPEND APP_DEBIAN_DEPENDS ", libfmt10")
endif()
set(CPACK_DEBIAN_PACKAGE_DEPENDS "${APP_DEBIAN_DEPENDS}")
set(CPACK_DEBIAN_PACKAGE_REPLACES "zeroacid")
set(CPACK_DEBIAN_PACKAGE_CONFLICTS "zeroacid")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_DEBIAN_PACKAGE_CONTROL_STRICT_PERMISSION TRUE)

configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/templates/conffiles.in"
    "${APP_GENERATED_DIR}/conffiles"
    @ONLY
)
configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/templates/postinst.in"
    "${APP_GENERATED_DIR}/postinst"
    @ONLY
)
file(CHMOD "${APP_GENERATED_DIR}/postinst"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
)
set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
    "${APP_GENERATED_DIR}/conffiles"
    "${APP_GENERATED_DIR}/postinst"
)

include(CPack)
