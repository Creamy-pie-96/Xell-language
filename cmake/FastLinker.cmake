# Use mold when it is installed and the compiler accepts it; otherwise keep the default linker.
option(XELL_USE_MOLD "Link with mold when available" ON)

if(XELL_USE_MOLD AND NOT MSVC AND NOT APPLE
   AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  find_program(MOLD_EXECUTABLE mold)
  if(MOLD_EXECUTABLE)
    include(CheckLinkerFlag)                 # CMake >= 3.18
    check_linker_flag(CXX "-fuse-ld=mold" XELL_HAS_MOLD)
    if(XELL_HAS_MOLD)
      add_link_options("-fuse-ld=mold")
      message(STATUS "Linker: mold (${MOLD_EXECUTABLE})")
    endif()
  endif()
endif()
