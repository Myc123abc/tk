set(grapheme_source_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../../vendor/libgrapheme")
set(grapheme_table_dir "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/gen")

set(grapheme_c_standard 99)
if(MSVC)
  # MSVC has a C11 mode but no C99 mode.
  set(grapheme_c_standard 11)
endif()

function(grapheme_add_table name)
  set(generator "libgrapheme-gen-${name}")
  add_executable(${generator}
    "${grapheme_source_dir}/gen/${name}.c"
    "${grapheme_source_dir}/gen/util.c"
  )
  set_target_properties(${generator} PROPERTIES
    C_STANDARD ${grapheme_c_standard}
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
  )

  set(inputs ${ARGN})
  list(TRANSFORM inputs PREPEND "${grapheme_source_dir}/data/")
  add_custom_command(
    OUTPUT "${grapheme_table_dir}/${name}.h"
    COMMAND "${CMAKE_COMMAND}"
      "-DGENERATOR=$<TARGET_FILE:${generator}>"
      "-DOUTPUT=${grapheme_table_dir}/${name}.h"
      -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/GenerateTable.cmake"
    DEPENDS ${generator} ${inputs}
      "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/GenerateTable.cmake"
    WORKING_DIRECTORY "${grapheme_source_dir}"
    VERBATIM
  )
endfunction()

# Inputs match the runtime table rules in the upstream Makefile.
grapheme_add_table(bidirectional BidiBrackets.txt BidiMirroring.txt DerivedBidiClass.txt UnicodeData.txt)
grapheme_add_table(case DerivedCoreProperties.txt UnicodeData.txt SpecialCasing.txt)
grapheme_add_table(character DerivedCoreProperties.txt emoji-data.txt GraphemeBreakProperty.txt)
grapheme_add_table(line emoji-data.txt EastAsianWidth.txt LineBreak.txt)
grapheme_add_table(sentence SentenceBreakProperty.txt)
grapheme_add_table(word WordBreakProperty.txt)

add_library(libgrapheme STATIC
  "${grapheme_source_dir}/src/bidirectional.c"
  "${grapheme_source_dir}/src/case.c"
  "${grapheme_source_dir}/src/character.c"
  "${grapheme_source_dir}/src/line.c"
  "${grapheme_source_dir}/src/sentence.c"
  "${grapheme_source_dir}/src/utf8.c"
  "${grapheme_source_dir}/src/util.c"
  "${grapheme_source_dir}/src/word.c"
  "${grapheme_table_dir}/bidirectional.h"
  "${grapheme_table_dir}/case.h"
  "${grapheme_table_dir}/character.h"
  "${grapheme_table_dir}/line.h"
  "${grapheme_table_dir}/sentence.h"
  "${grapheme_table_dir}/word.h"
)
add_library(libgrapheme::libgrapheme ALIAS libgrapheme)
set_target_properties(libgrapheme PROPERTIES
  C_STANDARD ${grapheme_c_standard}
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
  OUTPUT_NAME grapheme
)
target_include_directories(libgrapheme
  PUBLIC "${grapheme_source_dir}"
  # Upstream uses "../gen/*.h", which also resolves from the build's gen directory.
  PRIVATE "${grapheme_table_dir}"
)
