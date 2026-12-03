find_package(Threads REQUIRED)
add_executable(fastrpc_wait_test wait_test.cpp)
target_include_directories(fastrpc_wait_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(fastrpc_wait_test PRIVATE Mantids30_Protocol_FastRPC1 Threads::Threads)
add_test(NAME fastrpc_early_answer COMMAND fastrpc_wait_test)
add_test(NAME fastrpc_fixed_deadline COMMAND fastrpc_wait_test deadline)
add_test(NAME fastrpc_disconnect COMMAND fastrpc_wait_test disconnect)
set_tests_properties(fastrpc_early_answer fastrpc_fixed_deadline fastrpc_disconnect
    PROPERTIES TIMEOUT 10 LABELS "rpc;threads")

add_executable(fastrpc_regression_test regression_test.cpp)
target_include_directories(fastrpc_regression_test PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(fastrpc_regression_test PRIVATE Mantids30_Protocol_FastRPC1 Threads::Threads)
foreach(case close empty_errors oversized_answer queue_rejection method_reentry timeout_reentry unexpected_reentry
             complete_json method_length task_disconnect shutdown null_method bidirectional task_drain failed_write configuration truncated_frames)
    add_test(NAME fastrpc_${case} COMMAND fastrpc_regression_test ${case})
    set_tests_properties(fastrpc_${case} PROPERTIES TIMEOUT 6 LABELS "rpc;threads")
endforeach()
