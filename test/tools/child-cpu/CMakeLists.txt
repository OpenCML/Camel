# camel-child-cpu: the CPU time one command's process tree cost, and its whole tree killed when the
# bound comes first (see main.cpp). It links nothing of the product -- a job object on Windows,
# `getrusage(RUSAGE_CHILDREN)` on Linux and macOS, and one JSON line in a file -- so the test suite
# can measure a case on a host that has no libcamel at all, and a build of the tests needs no
# product target to bring it up.
add_executable(camel-child-cpu main.cpp)
target_compile_features(camel-child-cpu PRIVATE cxx_std_23)
set_target_properties(camel-child-cpu PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
if(MSVC)
    target_compile_options(camel-child-cpu PRIVATE /W4 /permissive-)
else()
    target_compile_options(camel-child-cpu PRIVATE -Wall -Wextra)
endif()