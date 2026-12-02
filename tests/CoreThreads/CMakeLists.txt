add_executable(safe_map2_test safe_map_test.cpp)
target_include_directories(safe_map2_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(safe_map2_test PRIVATE Mantids30_Core_Threads)
add_test(NAME core_threads_safe_map2 COMMAND safe_map2_test)
set_tests_properties(core_threads_safe_map2 PROPERTIES TIMEOUT 15 LABELS "threads;map")

add_executable(threads_regression_test threads_regression_test.cpp)
target_include_directories(threads_regression_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(threads_regression_test PRIVATE Mantids30_Core_Threads)

foreach(case_name
    map_destruction map_reentrant_stop map_waiters
    queue_capacity queue_timeout queue_concurrent
    collector_unstarted collector_lifecycle
    threaded_unstarted threaded_restart threaded_concurrent_start
    pool_inputs pool_lifecycle pool_timeout pool_stop_producer)
    add_test(NAME core_threads_${case_name} COMMAND threads_regression_test ${case_name})
    set_tests_properties(core_threads_${case_name} PROPERTIES TIMEOUT 15 LABELS "threads")
endforeach()
