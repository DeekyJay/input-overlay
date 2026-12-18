# Checks that the prebuilt SDL3 binaries in deps/sdl3/bin are the official
# SDL 3.2.22 release files (SDL3-devel-3.2.22-VC.zip from
# https://github.com/libsdl-org/SDL/releases/tag/release-3.2.22, whose SHA-256
# is 093821fcd2b0eafedc86e93713687136872a6556966db036feba2672f58586ed).
# The build stops if any of them has been changed. See deps/sdl3/PROVENANCE.md.

set(_sdl3_expected_hashes
    "x64/SDL3.dll=aef021c0dcad063d28817507509ae1df156b4bc33a20cd352ddae68c3c9c5210"
    "x64/SDL3.lib=bee99e146dfcc3f502a3a4fb811fdcf0570c38de410cb9b39ce8a988f50cd5e2"
    "x86/SDL3.dll=51ab4807d02e4b99c59e232df692f287d955538d3e685fa4e4930694b5b39c3f"
    "x86/SDL3.lib=69fa48b23ec31b15fd5fdf880f844c5c26f31efdaf8a1c4e24625250bf6b38bb")

function(verify_sdl3_binaries bin_dir)
  foreach(_entry IN LISTS _sdl3_expected_hashes)
    string(REPLACE "=" ";" _parts "${_entry}")
    list(GET _parts 0 _file)
    list(GET _parts 1 _expected)
    if(EXISTS "${bin_dir}/${_file}")
      file(SHA256 "${bin_dir}/${_file}" _actual)
      if(NOT _actual STREQUAL _expected)
        message(
          FATAL_ERROR
            "deps/sdl3/bin/${_file} doesn't match the official SDL 3.2.22 release "
            "(expected ${_expected}, got ${_actual}). See deps/sdl3/PROVENANCE.md.")
      endif()
    endif()
  endforeach()
endfunction()
