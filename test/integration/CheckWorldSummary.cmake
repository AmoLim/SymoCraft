cmake_minimum_required(VERSION 3.22)
if(NOT DEFINED GAME_EXECUTABLE OR NOT DEFINED OUTPUT_DIRECTORY)
    message(FATAL_ERROR "Missing world summary test paths")
endif()
file(MAKE_DIRECTORY "${OUTPUT_DIRECTORY}")
function(run_summary name)
    execute_process(COMMAND "${GAME_EXECUTABLE}" --world-summary ${ARGN}
        WORKING_DIRECTORY "${OUTPUT_DIRECTORY}" TIMEOUT 90
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    file(WRITE "${OUTPUT_DIRECTORY}/${name}.yaml" "${output}")
    file(WRITE "${OUTPUT_DIRECTORY}/${name}.stderr.log" "${error}")
    if(NOT "${result}" STREQUAL "0" OR NOT "${error}" STREQUAL "")
        message(FATAL_ERROR "World summary ${name} failed: ${result}\n${error}")
    endif()
    if(NOT output MATCHES "chunks: 441" OR NOT output MATCHES "final_digest: fnv1a64:")
        message(FATAL_ERROR "Incomplete world summary ${name}")
    endif()
    if(output MATCHES "OpenGL vendor:|\\[runtime\\] ready;")
        message(FATAL_ERROR "Headless mode entered the graphical startup path")
    endif()
    set(${name} "${output}" PARENT_SCOPE)
endfunction()
run_summary(first --seed 424242 --scene regression --checkpoint four-chunk --test-edits)
run_summary(second --seed 424242 --scene regression --checkpoint four-chunk --test-edits)
if(NOT "${first}" STREQUAL "${second}")
    message(FATAL_ERROR "Separate processes produced different world summaries")
endif()
message(STATUS "Full 441-chunk scene and edit summaries match across two headless processes")

run_summary(river --seed 12 --checkpoint river-shadow)
string(REGEX MATCH "terrain_digest: (fnv1a64:[0-9a-f]+)" terrain_match "${river}")
set(terrain_digest "${CMAKE_MATCH_1}")
if(NOT terrain_match OR NOT river MATCHES "scene_digest: ${terrain_digest}" OR
   NOT river MATCHES "final_digest: ${terrain_digest}" OR NOT river MATCHES "checkpoint: river-shadow" OR
   NOT river MATCHES "test_edits_applied: false" OR NOT river MATCHES "name: terrain")
    message(FATAL_ERROR "The river checkpoint must use the unedited terrain world and requested pose")
endif()

run_summary(sunbeams --seed 12 --checkpoint river-sunbeams)
if(NOT sunbeams MATCHES "final_digest: ${terrain_digest}" OR
   NOT sunbeams MATCHES "checkpoint: river-sunbeams" OR NOT sunbeams MATCHES "yaw: -38[.]7" OR
   NOT sunbeams MATCHES "pitch: 2[.]7" OR NOT sunbeams MATCHES "test_edits_applied: false" OR
   NOT sunbeams MATCHES "position:[\r\n ]+- -51[.]5[\r\n ]+- 93[.]9[0-9]*[\r\n ]+- -24[.]5")
    message(FATAL_ERROR "The sunbeam checkpoint must look up from beneath the canopy in the same unedited terrain world")
endif()
