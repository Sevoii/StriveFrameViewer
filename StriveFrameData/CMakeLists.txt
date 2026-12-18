cmake_minimum_required(VERSION 3.18)

set(TARGET StriveFrameData)
project(${TARGET})

set(CMAKE_CXX_STANDARD 23)

set(${TARGET}_Sources
        "${CMAKE_CURRENT_SOURCE_DIR}/src/arcsys.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/bbscript.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/dllmain.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/draw_utils.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/framebar.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/hitboxes.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/menu.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/rewind.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/sigscan.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/stage_sync.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/takeover.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/framedump.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/dummy_script.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/slot_diag.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/action_set.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/situation.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/object_dump.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/eddie.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/events.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/event_log.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/grading.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/bind_watcher.cpp"
        )

add_library(${TARGET} SHARED ${${TARGET}_Sources})
target_include_directories(${TARGET} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(${TARGET} PUBLIC UE4SS)
