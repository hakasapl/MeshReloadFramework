# The cases are a file each under cases\, in the order Cases.cpp lists them; the commands and probes they call are the
# components under tools\ (tools\Tools.h).
file(GLOB MRFTEST_CASES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cases/*.cpp")
file(GLOB MRFTEST_TOOLS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/*.cpp")

add_library(MRFTest SHARED MRFTest.cpp Harness.cpp Runner.cpp Cases.cpp ${MRFTEST_TOOLS} ${MRFTEST_CASES})

target_compile_features(MRFTest PRIVATE cxx_std_23)
target_precompile_headers(MRFTest PRIVATE "${PROJECT_SOURCE_DIR}/include/PCH.h")
target_include_directories(MRFTest PRIVATE "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(MRFTest PRIVATE CommonLibSSE::CommonLibSSE)
