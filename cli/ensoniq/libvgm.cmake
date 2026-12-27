# Use -DCMAKE_PROJECT_libvgmMain_INCLUDE=<absolute path to this file>.
# Apply both changes to the build tree only. Keep upstream checkouts clean.
function(studio_ensoniq)
  set(here "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
  set(es "${here}/../../refs/furnace/extern/vgsound_emu-modified/vgsound_emu/src/es550x")
  set(player "${CMAKE_SOURCE_DIR}/player/vgmplayer.cpp")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${player}")
  file(READ "${player}" code)
  # The upstream stub overwrites clock bit 31 with the output count.
  string(REPLACE "devCfg.flags = _hdrBuffer[0xD5];"
    "devCfg.flags = ((hdrClock >> 24) & 0x80) | (_hdrBuffer[0xD5] & 0x0F);" patched "${code}")
  if(patched STREQUAL code)
    message(FATAL_ERROR "Review ES550x config in the new libvgm version")
  endif()
  # The upstream dummy assumes a 20-bit stream. Furnace's serial output
  # already uses 16-bit levels. Match its calibration signal in the mix.
  string(REPLACE "0x800, 0x1000, 0x100, 0x800," "0x800, 0x80, 0x100, 0x800," patched "${patched}")
  string(REPLACE "0x40, 0x20, 0x100, 0x40," "0x40, 0x100, 0x100, 0x40," patched "${patched}")
  file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/studio-player.cpp" CONTENT "@patched@" @ONLY)
  set_source_files_properties("${player}" TARGET_DIRECTORY vgm-player PROPERTIES HEADER_FILE_ONLY YES)
  target_sources(vgm-player PRIVATE "${CMAKE_BINARY_DIR}/studio-player.cpp")
  target_include_directories(vgm-player PRIVATE "${CMAKE_SOURCE_DIR}/player")

  set_source_files_properties("${CMAKE_SOURCE_DIR}/emu/cores/es5506.c" TARGET_DIRECTORY vgm-emu PROPERTIES HEADER_FILE_ONLY YES)
  # Local adaptations to the zlib-licensed Furnace fork. Apply OTIS mute
  # before bus accumulation, use its 9 fractional bits, and guard malformed
  # OTTO serial clock widths against negative shifts.
  foreach(unit es5505 es5506 es550x_alu)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${es}/${unit}.cpp")
    file(READ "${es}/${unit}.cpp" modified)
    if(unit STREQUAL "es5505")
      string(REPLACE "m_ch.set_left(m_output[0]);" "m_ch.set_left(left_out());" modified "${modified}")
      string(REPLACE "m_ch.set_right(m_output[1]);" "m_ch.set_right(right_out());" modified "${modified}")
    elseif(unit STREQUAL "es5506")
      string(REPLACE "(20 - (m_w_end - m_w_st))" "std::max(0, 20 - (m_w_end - m_w_st))" modified "${modified}")
    else()
      string(REPLACE "(int)m_accum >> (int)2" "(int)m_accum >> (m_fraction - 9)" modified "${modified}")
    endif()
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/${unit}.cpp" CONTENT "// Adapted for VGM Studio by cli/ensoniq/libvgm.cmake\n@modified@" @ONLY)
    target_sources(vgm-emu PRIVATE "${CMAKE_BINARY_DIR}/${unit}.cpp")
  endforeach()
  target_sources(vgm-emu PRIVATE "${here}/device.cpp" "${es}/es550x.cpp" "${es}/es550x_filter.cpp")
  target_include_directories(vgm-emu PRIVATE "${es}")
  set_target_properties(vgm-emu PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
endfunction()
cmake_language(DEFER CALL studio_ensoniq)
