# Embed a SPIR-V binary as a C++ array of 32-bit words.
# Inputs: INPUT (the .spv file), OUTPUT (header to write), NAME (array name).
# The generated header lives in the build directory only; nothing generated
# is committed, and the distributed binary needs no shader files beside it.
if(NOT INPUT OR NOT OUTPUT OR NOT NAME)
  message(FATAL_ERROR "EmbedSpirv.cmake needs INPUT, OUTPUT and NAME")
endif()
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" hex_length)
math(EXPR byte_count "${hex_length} / 2")
math(EXPR remainder "${byte_count} % 4")
if(byte_count EQUAL 0 OR NOT remainder EQUAL 0)
  message(FATAL_ERROR "SPIR-V input ${INPUT} is empty or not a multiple of 4 bytes")
endif()
set(words "")
set(offset 0)
while(offset LESS hex_length)
  string(SUBSTRING "${hex}" ${offset} 8 word_hex)
  # SPIR-V words are stored little-endian in the file; emit the word value
  # so the array is correct regardless of host byte order.
  string(SUBSTRING "${word_hex}" 0 2 b0)
  string(SUBSTRING "${word_hex}" 2 2 b1)
  string(SUBSTRING "${word_hex}" 4 2 b2)
  string(SUBSTRING "${word_hex}" 6 2 b3)
  string(APPEND words "0x${b3}${b2}${b1}${b0}u,")
  math(EXPR offset "${offset} + 8")
endwhile()
file(WRITE "${OUTPUT}"
  "#pragma once\n"
  "// Generated at build time from SPIR-V; do not edit or commit.\n"
  "#include <cstdint>\n"
  "inline constexpr std::uint32_t ${NAME}[] = {${words}};\n")
