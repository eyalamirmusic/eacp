# What a realtime thread may call. An executable of its own because
# AllocationsChecker replaces malloc, free and operator new in the one it is
# linked into.
set(realtime_test_sources AllocationProbeTests.cpp StackTrace.cpp TestMain.cpp)
set(realtime_test_targets eacp-core AllocationsChecker)

if (APPLE)
    list(APPEND realtime_test_sources AllocationProbeTests-macOS.cpp)
    list(APPEND realtime_test_targets "-framework CoreText")
endif ()

if (EACP_HAS_THREADS)
    list(APPEND realtime_test_sources RealtimeHandOffTests.cpp)
endif ()

if (EACP_HAS_GPU)
    list(APPEND realtime_test_sources ComputeDispatchTests.cpp)
    list(APPEND realtime_test_targets eacp-gpu)

    if (EACP_HAS_THREADS)
        list(APPEND realtime_test_sources RealtimeComputeTests.cpp)
    endif ()
endif ()

nano_add_executable(RealtimeTests
        NO_MAIN
        SOURCES ${realtime_test_sources}
        TARGETS ${realtime_test_targets})

# The replaced allocators must not be inlined into the cases that call them.
set_target_properties(RealtimeTests PROPERTIES UNITY_BUILD OFF)
