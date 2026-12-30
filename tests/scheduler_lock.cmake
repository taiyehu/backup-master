# 相关用例均取得同一用户的调度器锁，允许其余测试继续并行。
foreach(case IN LISTS backup_test_cases)
    if(case MATCHES "PersistentRealtime|SchedulerBusySecretStop|SchedulerCrossProcessReload|AutomaticApi|GuiRoundTrip")
        set_tests_properties("${case}" PROPERTIES RESOURCE_LOCK backup_master_scheduler)
    endif()
endforeach()
