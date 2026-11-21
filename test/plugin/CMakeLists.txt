add_library(MRFTest SHARED MRFTest.cpp)

target_compile_features(MRFTest PRIVATE cxx_std_23)
target_precompile_headers(MRFTest PRIVATE "${PROJECT_SOURCE_DIR}/include/PCH.h")
target_include_directories(MRFTest PRIVATE "${PROJECT_SOURCE_DIR}/include")
target_link_libraries(MRFTest PRIVATE CommonLibSSE::CommonLibSSE)
