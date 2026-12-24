# The game modules for the simulator: like esp32p4-toolchain.cmake, for 32-bit x86 with the board's type sizes.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR i686)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_C_COMPILER gcc)
set(CMAKE_CXX_COMPILER g++)
set(flags "-m32 -msse2 -mfpmath=sse -funsigned-char -g -DLAKESHARK_ESP32=1 -DLAKESHARK_ENTITY_HISTORY=32")
set(CMAKE_C_FLAGS_INIT "${flags}")
set(CMAKE_CXX_FLAGS_INIT "${flags} -fcheck-new")
