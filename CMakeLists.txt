cmake_minimum_required(VERSION 3.22)

# Deliberately select sources directly: no upstream superbuild, FetchContent,
# package installation, network fetch, or mutation of the vendor snapshots.
set(dds_microcdr_sources
    vendor/microcdr/src/c/common.c
    vendor/microcdr/src/c/types/basic.c
    vendor/microcdr/src/c/types/string.c
    vendor/microcdr/src/c/types/array.c
    vendor/microcdr/src/c/types/sequence.c)
set(dds_xrce_sources
    vendor/microxrcedds_client/src/c/core/session/stream/input_best_effort_stream.c
    vendor/microxrcedds_client/src/c/core/session/stream/input_reliable_stream.c
    vendor/microxrcedds_client/src/c/core/session/stream/output_best_effort_stream.c
    vendor/microxrcedds_client/src/c/core/session/stream/output_reliable_stream.c
    vendor/microxrcedds_client/src/c/core/session/stream/stream_storage.c
    vendor/microxrcedds_client/src/c/core/session/stream/stream_id.c
    vendor/microxrcedds_client/src/c/core/session/stream/seq_num.c
    vendor/microxrcedds_client/src/c/core/session/session.c
    vendor/microxrcedds_client/src/c/core/session/session_info.c
    vendor/microxrcedds_client/src/c/core/session/submessage.c
    vendor/microxrcedds_client/src/c/core/session/object_id.c
    vendor/microxrcedds_client/src/c/core/serialization/xrce_types.c
    vendor/microxrcedds_client/src/c/core/serialization/xrce_header.c
    vendor/microxrcedds_client/src/c/core/serialization/xrce_subheader.c
    vendor/microxrcedds_client/src/c/util/ping.c
    vendor/microxrcedds_client/src/c/core/session/common_create_entities.c
    vendor/microxrcedds_client/src/c/core/session/create_entities_ref.c
    vendor/microxrcedds_client/src/c/core/session/create_entities_xml.c
    vendor/microxrcedds_client/src/c/core/session/create_entities_bin.c
    vendor/microxrcedds_client/src/c/core/session/read_access.c
    vendor/microxrcedds_client/src/c/core/session/write_access.c)
set(dds_sources ${dds_microcdr_sources} ${dds_xrce_sources}
    src/Client.cpp src/Cdr.cpp src/UdpTransport.cpp src/XrceTime.cpp)
set(dds_public_includes include vendor/microcdr/include vendor/microxrcedds_client/include)

if(COMMAND idf_component_register)
    idf_component_register(SRCS ${dds_sources} INCLUDE_DIRS ${dds_public_includes}
        REQUIRES grasp PRIV_REQUIRES lwip esp_timer)
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_20)
    set_target_properties(${COMPONENT_LIB} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
else()
    if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        project(DDS VERSION 0.1.0 LANGUAGES C CXX)
    else()
        enable_language(C)
    endif()
    if(NOT TARGET grasp::grasp)
        include("${CMAKE_CURRENT_LIST_DIR}/cmake/ESPOSDependencies.cmake")
        espos_require_dependency(grasp TARGET grasp::grasp)
    endif()
    add_library(dds STATIC ${dds_sources})
    add_library(dds::dds ALIAS dds)
    foreach(include_dir IN LISTS dds_public_includes)
        target_include_directories(dds PUBLIC "${CMAKE_CURRENT_LIST_DIR}/${include_dir}")
    endforeach()
    target_compile_features(dds PUBLIC cxx_std_20)
    set_target_properties(dds PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED YES)
    target_link_libraries(dds PUBLIC grasp::grasp)
    if(WIN32)
        target_link_libraries(dds PRIVATE ws2_32)
    endif()
endif()
