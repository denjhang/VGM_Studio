# Configure the actual upstream headless target. Replace only the CLI entry point,
# after Furnace has populated the target, without patching the checkout.
function(vgm_studio_preview)
  find_program(VGM_PYTHON NAMES python3 python REQUIRED)
  set(labels "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/taxonomy.py")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${labels}"
    "${CMAKE_SOURCE_DIR}/src/gui/guiConst.cpp"
    "${CMAKE_SOURCE_DIR}/src/engine/instrument.h" "${CMAKE_SOURCE_DIR}/src/engine/sample.h"
    "${CMAKE_SOURCE_DIR}/src/engine/sysDef.h")
  execute_process(COMMAND "${VGM_PYTHON}" "${labels}" "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_BINARY_DIR}/taxonomy.h" COMMAND_ERROR_IS_FATAL ANY)
  set_source_files_properties("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/preview.cpp"
    PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR}")
  get_target_property(sources furnace SOURCES)
  list(REMOVE_ITEM sources src/main.cpp src/cli/cli.cpp src/engine/winStuff.cpp)
  # dev258 MultiPCM's dump hook tests "a<7 && a>9" (always false)
  # and shifts an already extracted channel index twice. Both cause silence
  # in exported files. Correct the two expressions only in a build-local copy.
  set(platform "${CMAKE_SOURCE_DIR}/src/engine/platform")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${platform}/multipcm.cpp")
  file(READ "${platform}/multipcm.cpp" mpcm)
  if(mpcm MATCHES "a<7 && a>9")
    string(REPLACE "a<7 && a>9" "((a)&15)<7 || ((a)&15)==10" mpcm "${mpcm}")
    string(REPLACE "slotsMPCM[(c>>4)&0x1f]" "slotsMPCM[(c)&0x1f]" mpcm "${mpcm}")
    set(patched "${CMAKE_BINARY_DIR}/multipcm-vgm.cpp")
    file(GENERATE OUTPUT "${patched}" CONTENT "${mpcm}")
    set_source_files_properties("${patched}" PROPERTIES INCLUDE_DIRECTORIES "${platform}")
    list(REMOVE_ITEM sources src/engine/platform/multipcm.cpp)
    list(APPEND sources "${patched}")
  endif()
  # The pinned Furnace already implements the ES5506 dispatcher and ROM
  # writer, but its system table hides the exporter and disables instance 2.
  set(engine "${CMAKE_SOURCE_DIR}/src/engine")
  foreach(unit sysDef vgmOps)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${engine}/${unit}.cpp")
    file(READ "${engine}/${unit}.cpp" original)
    if(unit STREQUAL "sysDef")
      string(REPLACE "false, true, 0/*0x171*/, false, (1U<<DIV_SAMPLE_DEPTH_16BIT)"
        "false, true, 0x171, false, (1U<<DIV_SAMPLE_DEPTH_16BIT)" modified "${original}")
    else()
      string(REPLACE "willExport[i]=false;\n          hasES5505|="
        "willExport[i]=true;\n          hasES5505|=" modified "${original}")
    endif()
    if(modified STREQUAL original)
      message(FATAL_ERROR "Review the ES5506 export changes in ${unit}.cpp")
    endif()
    set(patched "${CMAKE_BINARY_DIR}/${unit}-vgm.cpp")
    file(CONFIGURE OUTPUT "${patched}" CONTENT "@modified@" @ONLY)
    set_source_files_properties("${patched}" PROPERTIES INCLUDE_DIRECTORIES "${engine}")
    list(REMOVE_ITEM sources "src/engine/${unit}.cpp")
    list(APPEND sources "${patched}")
  endforeach()
  list(APPEND sources "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/preview.cpp")
  set_target_properties(furnace PROPERTIES SOURCES "${sources}" OUTPUT_NAME furnace-preview)
  target_include_directories(furnace PRIVATE "${CMAKE_SOURCE_DIR}/src")
  target_link_options(furnace PRIVATE -municode)
endfunction()
cmake_language(DEFER CALL vgm_studio_preview)
