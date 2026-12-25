cmake_minimum_required(VERSION 3.21)
project(guikit_geo VERSION 1.0.0 LANGUAGES CXX)

if (PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

option(GUIKIT_GEO_BUILD_TESTS "Build GuiKit Geo unit tests" ${PROJECT_IS_TOP_LEVEL})
option(GUIKIT_GEO_EMBED_ASSETS "Embed built-in hydrographic GeoJSON chart into binary" ON)
option(GUIKIT_GEO_INSTALL "Enable CMake install targets for guikit_geo" ${PROJECT_IS_TOP_LEVEL})
option(GUIKIT_GEO_WITH_HIGHWAY "Enable Google Highway multi-target SIMD in guikit_geo" ON)

if (GUIKIT_GEO_BUILD_TESTS)
    enable_testing()
endif()

if (NOT EMSCRIPTEN AND NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    find_package(Threads REQUIRED)
endif()

if (NOT TARGET guikit::core)
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/guikit/CMakeLists.txt")
        add_subdirectory(third_party/guikit EXCLUDE_FROM_ALL)
    else()
        find_package(guikit REQUIRED)
    endif()
endif()

if (NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    if (NOT TARGET keel::http)
        if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/http/CMakeLists.txt")
            if (GUIKIT_GEO_INSTALL)
                add_subdirectory(third_party/http)
            else()
                add_subdirectory(third_party/http EXCLUDE_FROM_ALL)
            endif()
        else()
            find_package(keel_http REQUIRED)
        endif()
    endif()
endif()

set(GUIKIT_GEO_SOURCES
    src/guikit/geo/geo_json_io.cpp
    src/guikit/geo/geo_types.cpp
    src/guikit/geo/gis_render_engine.cpp
    src/guikit/geo/gis_s52_style.cpp
    src/guikit/geo/gis_symbols_hittest.cpp
    src/guikit/geo/gis_tile_cache.cpp
    src/guikit/geo/map_view.cpp
    src/guikit/geo/osm_raster_tile_provider.cpp
    src/guikit/geo/polygon_triangulator.cpp
)
set(_GEO_USE_HWY OFF)
if (GUIKIT_GEO_WITH_HIGHWAY AND TARGET hwy)
    set(_GEO_USE_HWY ON)
elseif (GUIKIT_GEO_WITH_HIGHWAY AND NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    find_package(hwy QUIET CONFIG)
    set(_hwy_imported_usable ON)
    if (MSVC AND TARGET hwy::hwy)
        get_target_property(_hwy_cfgs hwy::hwy IMPORTED_CONFIGURATIONS)
        if ((CMAKE_CONFIGURATION_TYPES OR CMAKE_BUILD_TYPE STREQUAL "Debug") AND NOT "DEBUG" IN_LIST _hwy_cfgs)
            set(_hwy_imported_usable OFF)
        endif()
    endif()
    if (TARGET hwy::hwy AND _hwy_imported_usable AND NOT TARGET hwy)
        add_library(hwy ALIAS hwy::hwy)
    endif()
    if (TARGET hwy)
        set(_GEO_USE_HWY ON)
    endif()
endif()
if (_GEO_USE_HWY)
    list(APPEND GUIKIT_GEO_SOURCES src/guikit/geo/geo_highway.cpp)
endif()

set(GUIKIT_GEO_GENERATED_ASSETS_CPP "${CMAKE_CURRENT_BINARY_DIR}/generated/geo_embedded_assets.cpp")
if (GUIKIT_GEO_EMBED_ASSETS)
    file(GLOB_RECURSE GUIKIT_GEO_ASSET_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/*"
    )
    add_custom_command(
        OUTPUT "${GUIKIT_GEO_GENERATED_ASSETS_CPP}"
        COMMAND "${CMAKE_COMMAND}"
            "-DASSETS_DIR=${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "-DOUTPUT_FILE=${GUIKIT_GEO_GENERATED_ASSETS_CPP}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateGeoAssets.cmake"
        DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateGeoAssets.cmake"
            ${GUIKIT_GEO_ASSET_FILES}
        COMMENT "Embedding GuiKit Geo assets into C++ binary"
        VERBATIM
    )
else()
    file(WRITE "${GUIKIT_GEO_GENERATED_ASSETS_CPP}"
        "namespace guikit::geo { void RegisterEmbeddedAssets() noexcept {} }\n"
    )
endif()

add_library(guikit_geo STATIC
    ${GUIKIT_GEO_SOURCES}
    "${GUIKIT_GEO_GENERATED_ASSETS_CPP}"
)
add_library(guikit::geo ALIAS guikit_geo)
set_target_properties(guikit_geo PROPERTIES EXPORT_NAME geo)

target_compile_features(guikit_geo PUBLIC cxx_std_20)
target_include_directories(guikit_geo
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(guikit_geo PUBLIC guikit::core keel::json)
if (_GEO_USE_HWY)
    target_link_libraries(guikit_geo PRIVATE hwy)
    target_compile_definitions(guikit_geo PRIVATE GUIKIT_GEO_WITH_HIGHWAY=1)
    if (MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set_source_files_properties(src/guikit/geo/geo_highway.cpp PROPERTIES COMPILE_OPTIONS "/wd4127;/bigobj")
    endif()
endif()
if (TARGET keel::http AND NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    target_link_libraries(guikit_geo PUBLIC keel::http)
endif()
if (NOT EMSCRIPTEN AND NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    target_link_libraries(guikit_geo PUBLIC Threads::Threads)
endif()

set(_GEO_STANDALONE_HEADERS ${GUIKIT_GEO_BUILD_TESTS})
if (KEEL_FREESTANDING OR CMAKE_SYSTEM_NAME STREQUAL "Generic")
    set(_GEO_STANDALONE_HEADERS OFF)
endif()

if (COMMAND guikit_enforce_guidelines)
    guikit_enforce_guidelines(guikit_geo
        HEADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include"
        ALLOWED_ANGLE_PREFIXES "hwy/"
        STANDALONE_HEADERS ${_GEO_STANDALONE_HEADERS}
        TEST_NAME guikit_geo_header_purity_scan
    )
endif()

if (GUIKIT_GEO_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(TARGETS guikit_geo
        EXPORT guikitGeoTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/guikit"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )
    install(EXPORT guikitGeoTargets
        FILE guikitGeoTargets.cmake
        NAMESPACE guikit::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/guikit_geo"
    )
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/guikit_geoConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_geoConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/guikit_geo"
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_geoConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_geoConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_geoConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/guikit_geo"
    )
endif()

if (GUIKIT_GEO_BUILD_TESTS AND TARGET guikit::guikit AND NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    add_executable(test_geo
        tests/test_geo.cpp
    )
    target_include_directories(test_geo PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(test_geo PRIVATE guikit::geo guikit::guikit)
    if (_GEO_USE_HWY)
        target_compile_definitions(test_geo PRIVATE GUIKIT_GEO_WITH_HIGHWAY=1)
    endif()
    if (TARGET guikit::sdl)
        target_link_libraries(test_geo PRIVATE guikit::sdl)
    endif()
    if (COMMAND guikit_enforce_guidelines)
        guikit_enforce_guidelines(test_geo)
    endif()
    add_test(NAME geo COMMAND test_geo)
endif()
