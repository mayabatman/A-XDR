include(FetchContent)
    FetchContent_Declare(
      googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    )

# Для Windows/MSVC: жёстко зашить настройки CRT
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(xdr_tests
    test_xdr.cpp
    test_c_api.cpp
)

target_link_libraries(xdr_tests PRIVATE
    axdr
    GTest::gtest_main
    GTest::gmock
)


include(GoogleTest)
gtest_discover_tests(xdr_tests DISCOVERY_MODE PRE_TEST) 