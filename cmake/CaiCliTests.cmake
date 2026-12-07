  if(CAI_BUILD_TESTS)
    add_test(NAME cai_cli_network_lifecycle COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_network_lifecycle_test.sh"
      "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_network_test>"
      "$<TARGET_FILE:cai_cli>")
    add_test(NAME cai_cli_network_stream COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_network_stream_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_network_lifecycle cai_cli_network_stream PROPERTIES
      TIMEOUT 60 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_network_tools COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_network_tools_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_network_test>")
    set_tests_properties(cai_cli_network_tools PROPERTIES TIMEOUT 40
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_prompt_listener COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_prompt_listener_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_network_test>"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_prompt_listener PROPERTIES TIMEOUT 40
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_mcp_forms COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_forms_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    add_test(NAME cai_cli_mcp_forms_roundtrip COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_forms_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "2026-07-28")
    set_tests_properties(cai_cli_mcp_forms cai_cli_mcp_forms_roundtrip PROPERTIES TIMEOUT 30
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_timestamps COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_timestamps_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_timestamps PROPERTIES TIMEOUT 25)
    add_test(NAME cai_cli_workspace_approval COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_workspace_approval_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_workspace_approval PROPERTIES TIMEOUT 20)
    add_test(NAME cai_app_workspace_approval COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_workspace_approval_test.sh"
      "$<TARGET_FILE:cai_app_worker_stack_host>")
    set_tests_properties(cai_app_workspace_approval PROPERTIES TIMEOUT 20 LABELS "cli;local;offline")
    add_library(cai_cli_storage_fixture OBJECT tests/cli_storage_fixture.c)
    target_link_libraries(cai_cli_storage_fixture PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_storage_fixture)
    function(cai_cli_use_storage_fixture target)
      target_sources(${target} PRIVATE $<TARGET_OBJECTS:cai_cli_storage_fixture>)
      target_link_options(${target} PRIVATE "-Wl,--wrap=lc_client_open")
    endfunction()
    add_executable(cai_cli_mock_fixture tests/cli_mock_fixture.c tests/cli_mcp_config_fixture.c
      tests/export_gate_fixture.c tests/cli_siwc_fixture.c)
    target_link_libraries(cai_cli_mock_fixture PRIVATE cai_cli_support cai_app_static)
    cai_configure_cli_target(cai_cli_mock_fixture)
    cai_cli_use_storage_fixture(cai_cli_mock_fixture)
    target_link_options(cai_cli_mock_fixture PRIVATE "-Wl,--wrap=cai_mcp_streamable_http_client_open")
    target_link_options(cai_cli_mock_fixture PRIVATE "-Wl,--wrap=cai_cli_pouch_prompt_save")
    target_link_options(cai_cli_mock_fixture PRIVATE "-Wl,--wrap=cai_cli_journal_view_open")
    target_link_options(cai_cli_mock_fixture PRIVATE "-Wl,--wrap=cai_siwc_login_start"
      "-Wl,--wrap=cai_siwc_auth_open" "-Wl,--wrap=cai_client_open"
      "-Wl,--wrap=cai_client_open_deferred_auth")
    add_executable(cai_terminal_peer tests/terminal_peer.c)
    add_test(NAME cai_cli_pipe COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pipe_test.sh" "$<TARGET_FILE:cai_cli>"
      "$<TARGET_FILE:cai_app_existing_host>")
    set_tests_properties(cai_cli_pipe PROPERTIES TIMEOUT 45)
    cai_configure_cli_target(cai_terminal_peer)
    add_test(NAME cai_cli_terminal_peer
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/terminal_peer_test.sh"
        "$<TARGET_FILE:cai_terminal_peer>")
    set_tests_properties(cai_cli_terminal_peer PROPERTIES TIMEOUT 5)
    find_program(CAI_TEST_PYTHON python3 REQUIRED)
    find_program(CAI_TEST_JQ jq REQUIRED)
    find_program(CAI_TEST_TMUX tmux REQUIRED)
    add_executable(cai_cli_softline_resize_repro tests/softline_resize_repro.c)
    target_link_libraries(cai_cli_softline_resize_repro PRIVATE softline::softline_static)
    cai_configure_cli_target(cai_cli_softline_resize_repro)
    add_executable(cai_cli_resize_fixture tests/cli_resize_fixture.c)
    target_link_options(cai_cli_resize_fixture PRIVATE -Wl,--wrap=sl_output_stream_write)
    target_link_libraries(cai_cli_resize_fixture PRIVATE cai_cli_support cai_app_static)
    cai_configure_cli_target(cai_cli_resize_fixture)
    cai_cli_use_storage_fixture(cai_cli_resize_fixture)
    add_test(NAME cai_cli_resize_settled
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_terminal_resize_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${CAI_TEST_TMUX}" settled)
    add_test(NAME cai_cli_resize_producer
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_terminal_resize_test.sh"
        "$<TARGET_FILE:cai_cli_resize_fixture>" "${CAI_TEST_TMUX}" producer)
    set_tests_properties(cai_cli_resize_settled cai_cli_resize_producer PROPERTIES TIMEOUT 30)
    foreach(_cai_resize_mode watch yield retained)
      set(_cai_resize_draft early)
      if(_cai_resize_mode STREQUAL "retained")
        set(_cai_resize_draft late)
      endif()
      add_test(NAME cai_cli_softline_resize_${_cai_resize_mode}_shrink
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/softline_resize_repro.sh"
          "$<TARGET_FILE:cai_cli_softline_resize_repro>" 120 30 60 18 "${_cai_resize_mode}" partial "${_cai_resize_draft}")
      add_test(NAME cai_cli_softline_resize_${_cai_resize_mode}_grow
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/softline_resize_repro.sh"
          "$<TARGET_FILE:cai_cli_softline_resize_repro>" 60 30 130 36 "${_cai_resize_mode}" complete "${_cai_resize_draft}")
      set_tests_properties(cai_cli_softline_resize_${_cai_resize_mode}_shrink
        cai_cli_softline_resize_${_cai_resize_mode}_grow PROPERTIES TIMEOUT 20)
    endforeach()
    # Compile the reusable presenter without application/store objects. This
    # fixture proves its link boundary while observing actual owner-side I/O.
    add_executable(cai_cli_geometry_test tests/cli_geometry_test.c
      cli/softline_presenter.c cli/transcript_presenter.c cli/literal.c cli/reasoning.c cli/theme.c cli/shell_text.c cli/error.c)
    target_link_options(cai_cli_geometry_test PRIVATE -Wl,--wrap=ioctl
      -Wl,--wrap=sl_output_stream_reconcile -Wl,--wrap=sl_output_stream_write)
    target_link_libraries(cai_cli_geometry_test PRIVATE cai_static
      softline::softline_static libmdf::mdf_static)
    cai_configure_cli_target(cai_cli_geometry_test)
    add_test(NAME cai_cli_geometry COMMAND cai_cli_geometry_test)
    add_executable(cai_cli_headless_client_test tests/headless_client_test.c)
    add_executable(cai_cli_bootstrap_test tests/cli_bootstrap_test.c
      cli/bootstrap.c cli/error.c)
    target_link_libraries(cai_cli_bootstrap_test PRIVATE cai_static)
    cai_configure_cli_target(cai_cli_bootstrap_test)
    target_compile_options(cai_cli_bootstrap_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_bootstrap COMMAND cai_cli_bootstrap_test)
    set_tests_properties(cai_cli_bootstrap PROPERTIES LABELS "unit;local;offline" TIMEOUT 10)
    add_executable(cai_cli_spawn_test tests/cli_spawn_test.c cli/spawn.c cli/bootstrap.c cli/process.c)
    target_link_libraries(cai_cli_spawn_test PRIVATE cai_app_static cai_cli_web)
    target_link_options(cai_cli_spawn_test PRIVATE -Wl,--wrap=lc_client_open -Wl,--wrap=execv)
    cai_configure_cli_target(cai_cli_spawn_test)
    target_compile_options(cai_cli_spawn_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_spawn COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_spawn_test.sh"
      "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_cli_spawn_test>")
    set_tests_properties(cai_cli_spawn PROPERTIES TIMEOUT 30)
    foreach(_quit_mode socket durable)
      if(_quit_mode STREQUAL "socket")
        set(_quit_target cai_cli)
      else()
        set(_quit_target cai_cli_mock_fixture)
      endif()
      add_test(NAME cai_cli_delayed_quit_${_quit_mode} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_delayed_quit_test.sh"
        "$<TARGET_FILE:${_quit_target}>" "${_quit_mode}")
      set_tests_properties(cai_cli_delayed_quit_${_quit_mode} PROPERTIES
        TIMEOUT 45 LABELS "cli;local;offline"
        ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    endforeach()
    target_link_libraries(cai_cli_headless_client_test PRIVATE cai_app_static)
    target_link_options(cai_cli_headless_client_test PRIVATE -Wl,--wrap=lc_client_open
      -Wl,--wrap=sl_output_stream_write)
    cai_configure_cli_target(cai_cli_headless_client_test)
    target_compile_options(cai_cli_headless_client_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_headless COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_headless_test.sh"
      "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_cli_headless_client_test>")
    set_tests_properties(cai_cli_headless PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_web COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_web_test.sh" "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_web PROPERTIES TIMEOUT 45 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    find_program(CAI_TEST_CHROMIUM NAMES chromium chromium-browser google-chrome chrome-headless-shell)
    find_program(CAI_TEST_CHROMEDRIVER NAMES chromedriver)
    if(CAI_TEST_CHROMIUM AND CAI_TEST_CHROMEDRIVER)
      add_test(NAME cai_cli_web_browser COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_web_browser_test.sh"
        "$<TARGET_FILE:cai_cli>" "${CAI_TEST_CHROMIUM}" "${CAI_TEST_CHROMEDRIVER}")
      set_tests_properties(cai_cli_web_browser PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77 LABELS "cli;local;offline")
    endif()
    add_test(NAME cai_cli_web_startup COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_web_startup_test.sh" "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_web_startup PROPERTIES TIMEOUT 30 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_terminate_headless COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_terminate_headless_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_terminate_headless PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_attach COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_attach_test.sh" "$<TARGET_FILE:cai_cli>"
      "$<TARGET_FILE:cai_cli_headless_client_test>" "$<TARGET_FILE:cai_app_terminal_host>")
    set_tests_properties(cai_cli_attach PROPERTIES TIMEOUT 45
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_batch COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_batch_test.sh" "$<TARGET_FILE:cai_cli>"
      "$<TARGET_FILE:cai_cli_headless_client_test>")
    set_tests_properties(cai_cli_batch PROPERTIES TIMEOUT 30)
    foreach(_batch_protocol responses chat_completions)
      foreach(_batch_scope review goal)
        add_test(NAME cai_cli_batch_commands_${_batch_protocol}_${_batch_scope} COMMAND bash
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_batch_commands_test.sh"
          "$<TARGET_FILE:cai_cli>" "${_batch_protocol}" "${_batch_scope}")
        set_tests_properties(cai_cli_batch_commands_${_batch_protocol}_${_batch_scope}
          PROPERTIES TIMEOUT 30 LABELS "cli;local;offline")
      endforeach()
    endforeach()
    add_test(NAME cai_cli_batch_shell COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_batch_shell_test.sh" "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_batch_shell PROPERTIES TIMEOUT 30 LABELS "cli;local;offline")
    add_executable(cai_cli_attach_boot_test tests/cli_attach_boot_test.c
      cli/attach.c cli/spawn.c cli/bootstrap.c cli/process.c)
    target_link_libraries(cai_cli_attach_boot_test PRIVATE cai_app_static cai_cli_web)
    target_link_options(cai_cli_attach_boot_test PRIVATE -Wl,--wrap=lc_client_open)
    cai_configure_cli_target(cai_cli_attach_boot_test)
    target_compile_options(cai_cli_attach_boot_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_attach_boot COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_attach_boot_test.sh"
      "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_cli_attach_boot_test>")
    set_tests_properties(cai_cli_attach_boot PROPERTIES TIMEOUT 30
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_developer_instructions COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_developer_instructions_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_developer_instructions PROPERTIES TIMEOUT 45
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    foreach(_chart_protocol responses chat_completions)
      add_test(NAME cai_cli_chart_instructions_${_chart_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_chart_instructions_test.sh"
        "$<TARGET_FILE:cai_cli>" "${_chart_protocol}")
      set_tests_properties(cai_cli_chart_instructions_${_chart_protocol} PROPERTIES
        TIMEOUT 45 LABELS "cli;local;offline"
        ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    endforeach()
    add_executable(cai_cli_progress_owner tests/cli_catalog_client_fixture.c tests/export_gate_fixture.c
      cli/main.c cli/feed_tcp.c cli/process.c cli/bootstrap.c cli/spawn.c cli/attach.c)
    target_link_libraries(cai_cli_progress_owner PRIVATE cai_app_static cai_cli_web)
    target_link_options(cai_cli_progress_owner PRIVATE -Wl,--wrap=cai_client_open)
    target_link_options(cai_cli_progress_owner PRIVATE -Wl,--wrap=cai_cli_journal_view_open)
    cai_configure_cli_target(cai_cli_progress_owner)
    add_executable(cai_cli_terminal_owner_control tests/terminal_owner_control.c)
    target_link_libraries(cai_cli_terminal_owner_control PRIVATE cai_app_static)
    target_link_options(cai_cli_terminal_owner_control PRIVATE -Wl,--wrap=lc_client_open)
    target_compile_options(cai_cli_terminal_owner_control PRIVATE -UNDEBUG)
    cai_configure_cli_target(cai_cli_terminal_owner_control)
    add_executable(cai_cli_handoff_host tests/app_terminal_host.c tests/terminal_handoff_guard.c)
    target_link_libraries(cai_cli_handoff_host PRIVATE cai_app_static)
    target_link_options(cai_cli_handoff_host PRIVATE -Wl,--wrap=lc_client_open
      -Wl,--wrap=sl_terminal_handoff -Wl,--wrap=mdf_pager_file -Wl,--wrap=mdf_pager_seekable_source -Wl,--wrap=sl_queue_backend_update
      -Wl,--wrap=sl_history_add -Wl,--wrap=sl_set_status_message)
    target_compile_options(cai_cli_handoff_host PRIVATE -UNDEBUG)
    cai_configure_cli_target(cai_cli_handoff_host)
    add_executable(cai_cli_help_source_test tests/help_source_test.c)
    target_link_libraries(cai_cli_help_source_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_help_source_test)
    target_compile_options(cai_cli_help_source_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_help_source COMMAND cai_cli_help_source_test)
    set_tests_properties(cai_cli_help_source PROPERTIES TIMEOUT 5
      LABELS "unit;local;offline")
    add_test(NAME cai_cli_pager COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pager_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_pager PROPERTIES TIMEOUT 40
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_pager_frame COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pager_frame_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_pager_frame PROPERTIES TIMEOUT 20)
    foreach(_cai_compat_mode native embed)
      add_test(NAME cai_cli_attached_handoff_${_cai_compat_mode} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_attached_handoff_test.sh"
        "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_cli_handoff_host>"
        "$<TARGET_FILE:cai_cli_terminal_owner_control>" "${_cai_compat_mode}")
      set_tests_properties(cai_cli_attached_handoff_${_cai_compat_mode}
        PROPERTIES TIMEOUT 45 LABELS "cli;local;offline")
      add_test(NAME cai_cli_command_progress_${_cai_compat_mode} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_command_progress_test.sh"
        "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_app_terminal_host>"
        "${_cai_compat_mode}" "$<TARGET_FILE:cai_cli_progress_owner>")
      set_tests_properties(cai_cli_command_progress_${_cai_compat_mode} PROPERTIES
        TIMEOUT 40 LABELS "cli;local;offline"
        ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
      add_test(NAME cai_startup_controls_${_cai_compat_mode} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_startup_controls_test.sh"
        "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_app_terminal_host>"
        "${_cai_compat_mode}")
      set_tests_properties(cai_startup_controls_${_cai_compat_mode} PROPERTIES
        TIMEOUT 45 LABELS "cli;local;offline"
        ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
      add_test(NAME cai_startup_compat_${_cai_compat_mode} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_startup_compat_test.sh"
        "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_app_terminal_host>"
        "${_cai_compat_mode}")
      set_tests_properties(cai_startup_compat_${_cai_compat_mode} PROPERTIES
        TIMEOUT 30 LABELS "cli;local;offline"
        ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    endforeach()
    add_test(NAME cai_cli_workspaces COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_workspaces_test.sh" "$<TARGET_FILE:cai_cli>"
      "$<TARGET_FILE:cai_cli_headless_client_test>" "$<TARGET_FILE:cai_app_terminal_host>")
    add_test(NAME cai_app_terminal_workspaces COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_workspaces_test.sh" "$<TARGET_FILE:cai_cli>"
      "$<TARGET_FILE:cai_cli_headless_client_test>" "$<TARGET_FILE:cai_app_terminal_host>" embed)
    set_tests_properties(cai_cli_workspaces cai_app_terminal_workspaces PROPERTIES TIMEOUT 45
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_executable(cai_cli_tool_result_test tests/cli_tool_result_test.c)
    target_link_libraries(cai_cli_tool_result_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_tool_result_test)
    target_compile_options(cai_cli_tool_result_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_tool_result COMMAND cai_cli_tool_result_test)
    add_executable(cai_cli_messages_test tests/cli_messages_test.c
      cli/identity.c cli/pouch.c cli/replay.c cli/pouch_stream.c cli/error.c cli/session_commands.c cli/log.c cli/log_environment.c cli/message_names.c
      cli/journal_projection.c cli/transcript.c cli/pouch_transcript.c cli/markdown_export.c cli/instructions.c)
    target_link_libraries(cai_cli_messages_test PRIVATE cai_static
      softline::softline_static lockdc::static)
    cai_configure_cli_target(cai_cli_messages_test)
    add_dependencies(cai_cli_messages_test cai_smith_prompt_asset)
    target_include_directories(cai_cli_messages_test PRIVATE "${CAI_SMITH_PRIVATE_INCLUDE_DIR}")
    target_compile_options(cai_cli_messages_test PRIVATE -UNDEBUG)
    cai_cli_use_storage_fixture(cai_cli_messages_test)
    add_test(NAME cai_cli_message_names COMMAND cai_cli_messages_test --names-only)
    add_test(NAME cai_cli_messages_native COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_messages_test.sh"
      "$<TARGET_FILE:cai_cli_messages_test>")
    set_tests_properties(cai_cli_messages_native PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_messages_startup_cancel COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_messages_test.sh"
      "$<TARGET_FILE:cai_cli_messages_test>" startup)
    set_tests_properties(cai_cli_messages_startup_cancel PROPERTIES TIMEOUT 3)
    add_test(NAME cai_cli_messages_integration COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_messages_integration_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_messages_integration PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_messages_toggle_failure COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_messages_toggle_failure_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_messages_toggle_failure PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_help COMMAND cai_cli --help)
    if(CAI_BUILD_LUA_TOOLS)
      add_executable(cai_plugins_seam_test tests/plugins_seam_test.c)
      target_link_libraries(cai_plugins_seam_test PRIVATE cai_static)
      cai_configure_c_target(cai_plugins_seam_test)
      target_compile_options(cai_plugins_seam_test PRIVATE -UNDEBUG)
      foreach(_plugin_protocol responses chat_completions)
        add_test(NAME cai_plugins_seam_${_plugin_protocol} COMMAND bash
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/plugins_seam_test.sh"
          "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_plugins_seam_test>" "${_plugin_protocol}")
        set_tests_properties(cai_plugins_seam_${_plugin_protocol} PROPERTIES
          LABELS "unit;local;offline" TIMEOUT 5)
        add_test(NAME cai_cli_plugins_${_plugin_protocol} COMMAND bash
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_plugins_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_plugin_protocol}")
        set_tests_properties(cai_cli_plugins_${_plugin_protocol} PROPERTIES
          LABELS "cli;local;offline" TIMEOUT 15
          ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
      endforeach()
    endif()
    add_test(NAME cai_cli_startup_text COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/app_startup_text_test.sh"
      "$<TARGET_FILE:cai_cli>" cai)
    set_tests_properties(cai_cli_startup_text PROPERTIES TIMEOUT 30)
    add_test(NAME cai_app_startup_text COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/app_startup_text_test.sh"
      "$<TARGET_FILE:cai_app_host>" host)
    set_tests_properties(cai_app_startup_text PROPERTIES LABELS "cli;local;offline" TIMEOUT 15
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_startup_spacing COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_startup_spacing_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_app_host>")
    set_tests_properties(cai_cli_startup_spacing PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_config
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_config_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    add_test(NAME cai_cli_home COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_home_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_home PROPERTIES TIMEOUT 15)
    set_tests_properties(cai_cli_config PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_export_paths COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_export_paths_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    add_test(NAME cai_cli_export_paths_executable COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_export_paths_test.sh"
      "$<TARGET_FILE:cai_cli>")
    add_test(NAME cai_cli_utility_boundary COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_utility_boundary_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_app_utility_host>")
    set_tests_properties(cai_cli_utility_boundary PROPERTIES TIMEOUT 20)
    set_tests_properties(cai_cli_export_paths cai_cli_export_paths_executable PROPERTIES TIMEOUT 15)
    foreach(protocol responses chat_completions)
      foreach(phase 1 3)
        add_test(NAME cai_cli_export_job_${protocol}_${phase} COMMAND bash
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_export_job_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${phase}" "${protocol}")
        set_tests_properties(cai_cli_export_job_${protocol}_${phase} PROPERTIES TIMEOUT 30)
      endforeach()
    endforeach()
    set(_cai_journal_lua_args)
    add_test(NAME cai_cli_export_persist COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_export_persist_test.sh"
      "$<TARGET_FILE:cai_cli_progress_owner>")
    set_tests_properties(cai_cli_export_persist PROPERTIES TIMEOUT 20)
    if(CAI_BUILD_LUA_RUNNER AND CAI_BUILD_LUA)
      list(APPEND _cai_journal_lua_args "$<TARGET_FILE:cai_lua_runner>" "${CMAKE_CURRENT_BINARY_DIR}/lua")
    endif()
    add_test(NAME cai_cli_journal COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_journal_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" ${_cai_journal_lua_args})
    set_tests_properties(cai_cli_journal PROPERTIES TIMEOUT 20)
    foreach(_stream_protocol responses chat_completions websocket)
      add_test(NAME cai_cli_provider_streaming_${_stream_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_provider_streaming_test.sh"
        "$<TARGET_FILE:cai_cli>" "${_stream_protocol}")
      set_tests_properties(cai_cli_provider_streaming_${_stream_protocol}
        PROPERTIES TIMEOUT 20)
    endforeach()
    foreach(_final_protocol responses chat_completions)
      add_test(NAME cai_cli_responsiveness_${_final_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_responsiveness_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_final_protocol}")
      set_tests_properties(cai_cli_responsiveness_${_final_protocol} PROPERTIES TIMEOUT 10)
      add_test(NAME cai_cli_completion_append_failure_${_final_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_responsiveness_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_final_protocol}" final_failure)
      set_tests_properties(cai_cli_completion_append_failure_${_final_protocol}
        PROPERTIES TIMEOUT 10)
      add_test(NAME cai_cli_capacity_${_final_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_capacity_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_final_protocol}")
      set_tests_properties(cai_cli_capacity_${_final_protocol} PROPERTIES TIMEOUT 10)
      add_test(NAME cai_cli_final_output_${_final_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_final_output_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_final_protocol}")
      set_tests_properties(cai_cli_final_output_${_final_protocol} PROPERTIES TIMEOUT 10)
    endforeach()
    foreach(_cai_mcp_protocol responses chat_completions)
      add_test(NAME cai_cli_mcp_inventory_${_cai_mcp_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_inventory_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_mcp_protocol}")
      set_tests_properties(cai_cli_mcp_inventory_${_cai_mcp_protocol}
        PROPERTIES TIMEOUT 45)
      add_test(NAME cai_cli_mcp_apps_${_cai_mcp_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_apps_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_mcp_protocol}")
      set_tests_properties(cai_cli_mcp_apps_${_cai_mcp_protocol} PROPERTIES TIMEOUT 45)
      add_test(NAME cai_cli_mcp_lazy_${_cai_mcp_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_lazy_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_mcp_protocol}")
      set_tests_properties(cai_cli_mcp_lazy_${_cai_mcp_protocol} PROPERTIES TIMEOUT 45)
      add_test(NAME cai_cli_mcp_large_inventory_${_cai_mcp_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_large_inventory_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_mcp_protocol}")
      set_tests_properties(cai_cli_mcp_large_inventory_${_cai_mcp_protocol} PROPERTIES TIMEOUT 45)
      add_test(NAME cai_cli_mcp_preview_${_cai_mcp_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_mcp_preview_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_mcp_protocol}")
      set_tests_properties(cai_cli_mcp_preview_${_cai_mcp_protocol} PROPERTIES TIMEOUT 45)
    endforeach()
    foreach(_cai_agents_protocol responses chat_completions)
      add_test(NAME cai_cli_tool_policy_${_cai_agents_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tool_policy_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_agents_protocol}")
      set_tests_properties(cai_cli_tool_policy_${_cai_agents_protocol} PROPERTIES TIMEOUT 45)
      add_test(NAME cai_cli_agents_md_${_cai_agents_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_agents_md_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_agents_protocol}")
      set_tests_properties(cai_cli_agents_md_${_cai_agents_protocol} PROPERTIES TIMEOUT 45)
    endforeach()
    add_test(NAME cai_cli_skills
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_skills_test.sh" "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_skills PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_skills_inventory COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_skills_inventory_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_skills_inventory PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_review_defaults COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_review_defaults_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_review_defaults PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_review_and_fix COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_review_and_fix_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_review_and_fix PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_chrome
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/chrome_test.sh"
        cli "$<TARGET_FILE:cai_cli_mock_fixture>" "${CMAKE_CURRENT_BINARY_DIR}"
        "$<TARGET_FILE:cai_chrome_client_fixture>")
    set_tests_properties(cai_cli_chrome PROPERTIES LABELS "integration;local;offline" TIMEOUT 90)
    add_test(NAME cai_cli_chrome_stop COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/chrome_stop_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_chrome_client_fixture>")
    set_tests_properties(cai_cli_chrome_stop PROPERTIES LABELS "cli;local;offline" TIMEOUT 15)

    add_executable(cai_cli_shell_fixture tests/cli_shell_fixture.c)
    target_link_libraries(cai_cli_shell_fixture PRIVATE cai_cli_support cai_app_static)
    cai_configure_cli_target(cai_cli_shell_fixture)
    cai_cli_use_storage_fixture(cai_cli_shell_fixture)
    add_test(NAME cai_cli_trim
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_trim_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_shell_fixture>"
        "$<TARGET_FILE:cai_cli_pouch_startup_test>")
    set_tests_properties(cai_cli_trim PROPERTIES TIMEOUT 45)
    foreach(_protocol responses chat_completions)
      add_test(NAME cai_cli_revert_last_${_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_revert_last_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_protocol}")
      set_tests_properties(cai_cli_revert_last_${_protocol} PROPERTIES TIMEOUT 40)
    endforeach()
    add_executable(cai_cli_settings_fixture tests/cli_settings_fixture.c)
    target_link_libraries(cai_cli_settings_fixture PRIVATE cai_cli_support cai_app_static)
    cai_configure_cli_target(cai_cli_settings_fixture)
    cai_cli_use_storage_fixture(cai_cli_settings_fixture)
    add_test(NAME cai_cli_tier
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tier_test.sh"
        "$<TARGET_FILE:cai_cli_settings_fixture>")
    set_tests_properties(cai_cli_tier PROPERTIES TIMEOUT 30)
    add_executable(cai_cli_spinner_test tests/cli_spinner_test.c)
    target_link_libraries(cai_cli_spinner_test PRIVATE cai_cli_support cai_app_static)
    cai_configure_cli_target(cai_cli_spinner_test)
    target_compile_options(cai_cli_spinner_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_spinner COMMAND cai_cli_spinner_test)
    add_test(NAME cai_cli_model_catalog
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_model_catalog_test.sh"
        "$<TARGET_FILE:cai_cli_settings_fixture>")
    set_tests_properties(cai_cli_model_catalog PROPERTIES TIMEOUT 30)
    add_test(NAME cai_cli_context_metadata
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_context_metadata_test.sh"
        "$<TARGET_FILE:cai_cli_settings_fixture>")
    add_test(NAME cai_cli_pty_capture
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pty_capture_test.sh"
        "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_cli_terminal_owner_control>")
    add_test(NAME cai_cli_pty_capture_embed
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pty_capture_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_terminal_owner_control>")
    set_tests_properties(cai_cli_context_metadata cai_cli_pty_capture cai_cli_pty_capture_embed PROPERTIES TIMEOUT 45)
    foreach(_cai_settings_protocol responses chat_completions)
      add_test(NAME cai_cli_settings_${_cai_settings_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_settings_test.sh"
          "$<TARGET_FILE:cai_cli_settings_fixture>" "${_cai_settings_protocol}")
      set_tests_properties(cai_cli_settings_${_cai_settings_protocol} PROPERTIES TIMEOUT 45)
    endforeach()
    add_test(NAME cai_cli_shell_context
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_shell_context_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_shell_fixture>")
    set_tests_properties(cai_cli_shell_context PROPERTIES TIMEOUT 30)
    add_executable(cai_cli_shell_runner_test tests/cli_shell_runner_test.c cli/shell.c cli/shell_text.c cli/pouch_stream.c cli/error.c)
    target_link_libraries(cai_cli_shell_runner_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_shell_runner_test)
    target_compile_options(cai_cli_shell_runner_test PRIVATE -UNDEBUG)
    target_link_options(cai_cli_shell_runner_test PRIVATE "-Wl,--wrap=read")
    add_test(NAME cai_cli_shell_runner COMMAND cai_cli_shell_runner_test "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(cai_cli_shell_runner PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_shell_draft COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_shell_draft_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_shell_draft PROPERTIES TIMEOUT 15)
    add_executable(cai_cli_options_test tests/cli_options_test.c cli/options.c cli/help.c cli/typing.c)
    add_executable(cai_cli_todo_view_test tests/cli_todo_view_test.c)
    target_link_libraries(cai_cli_todo_view_test PRIVATE cai_app_static)
    cai_configure_cli_target(cai_cli_todo_view_test)
    target_compile_options(cai_cli_todo_view_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_todo_view COMMAND cai_cli_todo_view_test)
    target_link_libraries(cai_cli_options_test PRIVATE cai_static)
    target_include_directories(cai_cli_options_test PRIVATE
      "${CAI_PUBLIC_INCLUDE_DIR}" "${CAI_GENERATED_INCLUDE_DIR}")
    cai_configure_cli_target(cai_cli_options_test)
    add_test(NAME cai_cli_options COMMAND cai_cli_options_test)
    foreach(_cai_ids_protocol responses chat_completions)
      add_test(NAME cai_cli_status_ids_${_cai_ids_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_status_ids_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_ids_protocol}")
      set_tests_properties(cai_cli_status_ids_${_cai_ids_protocol} PROPERTIES TIMEOUT 15)
    endforeach()
    add_executable(cai_cli_replay_test tests/cli_replay_test.c)
    target_link_libraries(cai_cli_replay_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_replay_test)
    target_compile_options(cai_cli_replay_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_replay_unit COMMAND cai_cli_replay_test)
    add_executable(cai_cli_replay_tools_test tests/cli_replay_tools_test.c)
    target_link_libraries(cai_cli_replay_tools_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_replay_tools_test)
    target_compile_options(cai_cli_replay_tools_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_replay_tools COMMAND cai_cli_replay_tools_test)
    set_tests_properties(cai_cli_replay_tools PROPERTIES LABELS "cli;local;offline" TIMEOUT 5)
    foreach(_replay_protocol responses chat_completions)
      add_test(NAME cai_cli_reasoning_replay_${_replay_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_reasoning_replay_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_replay_protocol}")
      set_tests_properties(cai_cli_reasoning_replay_${_replay_protocol} PROPERTIES
        LABELS "cli;local;offline" TIMEOUT 20)
      add_test(NAME cai_cli_tool_replay_${_replay_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tool_replay_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_replay_protocol}")
      set_tests_properties(cai_cli_tool_replay_${_replay_protocol} PROPERTIES
        LABELS "cli;local;offline" TIMEOUT 15)
    endforeach()
    set_tests_properties(cai_cli_replay_unit PROPERTIES TIMEOUT 5)
    add_test(NAME cai_app_reasoning_replay COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_reasoning_replay_test.sh"
      "$<TARGET_FILE:cai_app_host>" responses host)
    set_tests_properties(cai_app_reasoning_replay PROPERTIES
      LABELS "cli;local;offline" TIMEOUT 20
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_replay_tail COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_replay_tail_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_replay_tail PROPERTIES TIMEOUT 20)
    add_test(NAME cai_cli_remote_replay COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_replay_tail_test.sh"
      "$<TARGET_FILE:cai_cli>" remote)
    add_test(NAME cai_app_terminal_replay COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_replay_tail_test.sh"
      "$<TARGET_FILE:cai_cli>" embed "$<TARGET_FILE:cai_app_terminal_host>")
    set_tests_properties(cai_cli_remote_replay cai_app_terminal_replay PROPERTIES
      TIMEOUT 45 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_remote_review COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_remote_review_test.sh"
      "$<TARGET_FILE:cai_cli>")
    add_test(NAME cai_app_terminal_review COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_remote_review_test.sh"
      "$<TARGET_FILE:cai_cli>" embed "$<TARGET_FILE:cai_app_terminal_host>")
    set_tests_properties(cai_cli_remote_review cai_app_terminal_review PROPERTIES
      TIMEOUT 30 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_executable(cai_cli_temp_unit_test tests/cli_temp_unit_test.c)
    target_link_libraries(cai_cli_temp_unit_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_temp_unit_test)
    target_compile_options(cai_cli_temp_unit_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_temp_unit COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_temp_unit_test.sh"
      "$<TARGET_FILE:cai_cli_temp_unit_test>" "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(cai_cli_temp_unit PROPERTIES TIMEOUT 5)
    add_test(NAME cai_cli_temp COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_temp_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_app_controls_host>")
    set_tests_properties(cai_cli_temp PROPERTIES TIMEOUT 30)
    add_test(NAME cai_cli_temp_owner COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_temp_owner_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_temp_owner PROPERTIES TIMEOUT 20)
    add_executable(cai_cli_runtime_options_test tests/cli_runtime_options_test.c)
    add_executable(cai_cli_startup_test tests/cli_startup_test.c)
    target_link_libraries(cai_cli_startup_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_startup_test)
    target_compile_options(cai_cli_startup_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_startup_intents COMMAND cai_cli_startup_test)
    set_tests_properties(cai_cli_startup_intents PROPERTIES TIMEOUT 5
      LABELS "unit;local;offline")
    target_link_libraries(cai_cli_runtime_options_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_runtime_options_test)
    add_test(NAME cai_cli_runtime_options COMMAND cai_cli_runtime_options_test
      "${CMAKE_CURRENT_BINARY_DIR}")
    add_executable(cai_cli_storage_stream_test
      tests/cli_storage_stream_test.c cli/pouch_stream.c cli/error.c)
    target_link_libraries(cai_cli_storage_stream_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_storage_stream_test)
    add_test(NAME cai_cli_storage_stream COMMAND cai_cli_storage_stream_test)
    set_tests_properties(cai_cli_storage_stream PROPERTIES TIMEOUT 30)
    add_executable(cai_cli_reasoning_test tests/cli_reasoning_test.c)
    target_link_libraries(cai_cli_reasoning_test PRIVATE cai_cli_support cai_app_static)
    cai_configure_cli_target(cai_cli_reasoning_test)
    add_test(NAME cai_cli_reasoning COMMAND cai_cli_reasoning_test)
    add_test(NAME cai_cli_auto_compact_status COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_auto_compact_status_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_auto_compact_status PROPERTIES
      LABELS "cli;local;offline" TIMEOUT 15)
    add_test(NAME cai_cli_tool_markdown COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tool_markdown_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_tool_markdown PROPERTIES
      LABELS "cli;local;offline" TIMEOUT 15)
    foreach(_wait_protocol responses chat_completions)
      foreach(_wait_scenario process foreground)
        add_test(NAME cai_cli_command_${_wait_scenario}_${_wait_protocol}
          COMMAND bash
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_command_wait_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_wait_protocol}"
          "${_wait_scenario}")
        set_tests_properties(cai_cli_command_${_wait_scenario}_${_wait_protocol}
          PROPERTIES LABELS "cli;local;offline" TIMEOUT 15)
      endforeach()
    endforeach()
    if(CAI_TARGET_ID MATCHES "-linux-gnu$")
      add_test(NAME cai_cli_review_stack COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_review_stack_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
      set_tests_properties(cai_cli_review_stack PROPERTIES
        # Three application invocations share real encrypted storage. Keep the
        # reopen/handoff sequence intact and allow for filesystem contention.
        LABELS "cli;local;offline" TIMEOUT 20)
    endif()
    foreach(_review_fix_protocol responses chat_completions)
      add_test(NAME cai_cli_review_fix_tool_${_review_fix_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_review_fix_tool_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_review_fix_protocol}")
      set_tests_properties(cai_cli_review_fix_tool_${_review_fix_protocol}
        PROPERTIES LABELS "cli;local;offline" TIMEOUT 15)
    endforeach()
    add_executable(cai_cli_log_test tests/cli_log_test.c
      cli/identity.c cli/log.c cli/log_environment.c cli/pouch_stream.c cli/error.c)
    target_link_libraries(cai_cli_log_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_log_test)
    add_test(NAME cai_cli_log COMMAND cai_cli_log_test "${CMAKE_CURRENT_BINARY_DIR}")
    add_executable(cai_cli_startup_fixture tests/cli_startup_fixture.c)
    target_link_libraries(cai_cli_startup_fixture PRIVATE cai_cli_support cai_app_static)
    target_link_options(cai_cli_startup_fixture PRIVATE "-Wl,--wrap=cai_cli_presenter_introduction")
    cai_configure_cli_target(cai_cli_startup_fixture)
    target_compile_options(cai_cli_startup_fixture PRIVATE -UNDEBUG)
    cai_cli_use_storage_fixture(cai_cli_startup_fixture)
    add_test(NAME cai_cli_startup
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_startup_test.sh"
        "$<TARGET_FILE:cai_cli_startup_fixture>")
    set_tests_properties(cai_cli_startup PROPERTIES TIMEOUT 30)
    add_executable(cai_cli_quota_refresh_test tests/cli_quota_refresh_test.c
      cli/quota_refresh.c cli/pouch_stream.c cli/error.c)
    target_link_libraries(cai_cli_quota_refresh_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_quota_refresh_test)
    target_compile_options(cai_cli_quota_refresh_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_quota_refresh COMMAND cai_cli_quota_refresh_test)
    set_tests_properties(cai_cli_quota_refresh PROPERTIES TIMEOUT 30)
    add_executable(cai_cli_pouch_startup_test tests/cli_pouch_startup_test.c
      cli/identity.c cli/replay.c cli/pouch_stream.c cli/error.c cli/log.c cli/log_environment.c
      cli/journal_projection.c cli/transcript.c)
    target_link_libraries(cai_cli_pouch_startup_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_pouch_startup_test)
    target_compile_options(cai_cli_pouch_startup_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_pouch_startup
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_startup_test.sh"
        "$<TARGET_FILE:cai_cli_pouch_startup_test>" "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(cai_cli_pouch_startup PROPERTIES TIMEOUT 60)
    add_test(NAME cai_cli_collection_leases COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_startup_test.sh"
      "$<TARGET_FILE:cai_cli_pouch_startup_test>" "${CMAKE_CURRENT_BINARY_DIR}" --leases)
    set_tests_properties(cai_cli_collection_leases PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_atomic_trim COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_startup_test.sh"
      "$<TARGET_FILE:cai_cli_pouch_startup_test>" "${CMAKE_CURRENT_BINARY_DIR}" --cuts)
    set_tests_properties(cai_cli_atomic_trim PROPERTIES TIMEOUT 10)
    add_test(NAME cai_cli_chunked_journal COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_startup_test.sh"
      "$<TARGET_FILE:cai_cli_pouch_startup_test>" "${CMAKE_CURRENT_BINARY_DIR}" --chunked)
    set_tests_properties(cai_cli_chunked_journal PROPERTIES TIMEOUT 20)
    add_test(NAME cai_cli_workspace_approval_storage COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_startup_test.sh"
      "$<TARGET_FILE:cai_cli_pouch_startup_test>" "${CMAKE_CURRENT_BINARY_DIR}" --approvals)
    set_tests_properties(cai_cli_workspace_approval_storage PROPERTIES TIMEOUT 5)
    add_test(NAME cai_cli_collection_ownership COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_collection_ownership_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_collection_ownership PROPERTIES TIMEOUT 20)
    add_test(NAME cai_cli_workspace_ownership COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_collection_ownership_test.sh"
      "$<TARGET_FILE:cai_cli>" socket)
    set_tests_properties(cai_cli_workspace_ownership PROPERTIES TIMEOUT 20)
    add_test(NAME cai_cli_replay_limits
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_replay_limits_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_pouch_startup_test>")
    set_tests_properties(cai_cli_replay_limits PROPERTIES TIMEOUT 30)
    add_executable(cai_cli_pouch_compaction_test tests/cli_pouch_compaction_test.c
      cli/identity.c cli/replay.c cli/pouch_stream.c cli/error.c cli/log.c cli/log_environment.c
      cli/journal_projection.c cli/transcript.c)
    target_link_libraries(cai_cli_pouch_compaction_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_pouch_compaction_test)
    target_compile_options(cai_cli_pouch_compaction_test PRIVATE -UNDEBUG)
    target_link_options(cai_cli_pouch_compaction_test PRIVATE "-Wl,--wrap=pthread_cond_timedwait")
    add_test(NAME cai_cli_pouch_compaction
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_compaction_test.sh"
        "$<TARGET_FILE:cai_cli>" "$<TARGET_FILE:cai_cli_pouch_compaction_test>")
    set_tests_properties(cai_cli_pouch_compaction PROPERTIES TIMEOUT 60)
    add_test(NAME cai_cli_pouch_recovery
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_pouch_recovery_test.sh"
        "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_pouch_recovery PROPERTIES TIMEOUT 30)
    add_test(NAME cai_cli_idle
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_idle_test.sh"
        "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_idle PROPERTIES TIMEOUT 45)
    add_executable(cai_cli_status_test tests/cli_status_test.c cli/status.c cli/statusline.c)
    target_link_libraries(cai_cli_status_test PRIVATE cai_static
      softline::softline_static)
    cai_configure_cli_target(cai_cli_status_test)
    add_test(NAME cai_cli_status COMMAND cai_cli_status_test)
    add_test(NAME cai_cli_branch COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_branch_test.sh"
      "$<TARGET_FILE:cai_cli_status_test>")
    set_tests_properties(cai_cli_branch PROPERTIES TIMEOUT 10)
    add_test(NAME cai_cli_status_fields COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_status_fields_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_status_fields PROPERTIES TIMEOUT 10)
    add_executable(cai_cli_theme_test tests/cli_theme_test.c)
    target_link_libraries(cai_cli_theme_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_theme_test)
    target_compile_options(cai_cli_theme_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_theme COMMAND cai_cli_theme_test)
    foreach(_review_theme_protocol responses chat_completions)
      add_test(NAME cai_cli_review_presentation_${_review_theme_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_review_presentation_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_review_theme_protocol}")
      set_tests_properties(cai_cli_review_presentation_${_review_theme_protocol}
        PROPERTIES TIMEOUT 25 LABELS "cli;local;offline")
    endforeach()
    add_test(NAME cai_cli_review_presentation_plain
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_review_presentation_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" responses plain)
    set_tests_properties(cai_cli_review_presentation_plain PROPERTIES
      TIMEOUT 15 LABELS "cli;local;offline")
    add_test(NAME cai_cli_themes COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_themes_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_themes PROPERTIES TIMEOUT 20)
    add_executable(cai_cli_review_report_test
      tests/cli_review_report_test.c cli/review_report.c)
    target_link_libraries(cai_cli_review_report_test PRIVATE cai_static)
    cai_configure_cli_target(cai_cli_review_report_test)
    add_test(NAME cai_cli_review_report COMMAND cai_cli_review_report_test)
    add_test(NAME cai_cli_sessions
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_sessions_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME cai_cli_session_all COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_session_all_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_session_all PROPERTIES TIMEOUT 20)
    add_executable(cai_cli_resume_selection_test tests/cli_resume_selection_test.c)
    target_link_libraries(cai_cli_resume_selection_test PRIVATE cai_cli_support)
    target_link_options(cai_cli_resume_selection_test PRIVATE
      "-Wl,--wrap=cai_cli_pouch_list")
    cai_configure_cli_target(cai_cli_resume_selection_test)
    target_compile_options(cai_cli_resume_selection_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_resume_selection COMMAND cai_cli_resume_selection_test)
    add_test(NAME cai_cli_startup_resume COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_startup_resume_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_startup_resume PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_providers
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_providers_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME cai_cli_auth_dependency COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_auth_dependency_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_auth_dependency PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_completions COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_completions_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_completions PROPERTIES TIMEOUT 30)
    add_test(NAME cai_cli_stored_agents COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_stored_agents_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_stored_agents PROPERTIES TIMEOUT 60)
    add_test(NAME cai_cli_agent_packages COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_agent_packages_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_agent_packages PROPERTIES TIMEOUT 90)
    add_test(NAME cai_app_agent_packages COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_agent_packages_test.sh"
      "$<TARGET_FILE:cai_app_worker_stack_host>")
    set_tests_properties(cai_app_agent_packages PROPERTIES TIMEOUT 90
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_agent_edit COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_agent_edit_test.sh"
      "$<TARGET_FILE:cai_cli>")
    add_test(NAME cai_app_agent_edit COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_agent_edit_test.sh"
      "$<TARGET_FILE:cai_app_worker_stack_host>")
    set_tests_properties(cai_cli_agent_edit cai_app_agent_edit PROPERTIES
      TIMEOUT 45 LABELS "cli;local;offline")
    add_test(NAME cai_cli_prompt_catalog COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_prompt_catalog_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_prompt_catalog PROPERTIES TIMEOUT 15
      LABELS "cli;local;offline")
    add_test(NAME cai_cli_agent_activation COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_agent_activation_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_agent_activation PROPERTIES TIMEOUT 90
      LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_executable(cai_stored_agents_test tests/stored_agents_test.c
      $<TARGET_OBJECTS:cai_cli_storage_fixture>)
    target_link_libraries(cai_stored_agents_test PRIVATE cai_cli_support)
    target_link_options(cai_stored_agents_test PRIVATE
      "-Wl,--wrap=lc_client_open" "-Wl,--wrap=lc_lease_attach")
    cai_configure_cli_target(cai_stored_agents_test)
    target_compile_options(cai_stored_agents_test PRIVATE -UNDEBUG)
    add_test(NAME cai_stored_agents COMMAND cai_stored_agents_test "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(cai_stored_agents PROPERTIES TIMEOUT 15 LABELS "unit;local;offline")
    add_test(NAME cai_cli_remote_completions COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_completions_test.sh"
      "$<TARGET_FILE:cai_cli>" remote "$<TARGET_FILE:cai_app_terminal_host>")
    add_test(NAME cai_app_terminal_completions COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_completions_test.sh"
      "$<TARGET_FILE:cai_cli>" embed "$<TARGET_FILE:cai_app_terminal_host>")
    set_tests_properties(cai_cli_remote_completions cai_app_terminal_completions
      PROPERTIES TIMEOUT 60 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_executable(cai_cli_completion_resolver_test tests/cli_completion_resolver_test.c)
    add_executable(cai_cli_input_adapter_test tests/cli_input_adapter_test.c)
    target_link_libraries(cai_cli_input_adapter_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_input_adapter_test)
    target_compile_options(cai_cli_input_adapter_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_input_adapter COMMAND cai_cli_input_adapter_test)
    set_tests_properties(cai_cli_input_adapter PROPERTIES LABELS "cli;local;offline" TIMEOUT 10)
    target_link_libraries(cai_cli_completion_resolver_test PRIVATE cai_cli_support)
    target_link_options(cai_cli_completion_resolver_test PRIVATE "-Wl,--wrap=sl_set_completion_providers")
    cai_configure_cli_target(cai_cli_completion_resolver_test)
    target_compile_options(cai_cli_completion_resolver_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_completion_resolver COMMAND cai_cli_completion_resolver_test "${CMAKE_CURRENT_BINARY_DIR}")
    add_test(NAME cai_cli_login
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_login_test.sh"
        "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_login PROPERTIES TIMEOUT 40
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_test(NAME cai_cli_siwc COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_siwc_test.sh" "$<TARGET_FILE:cai_cli_mock_fixture>")
    # Keep the standalone attach and owner startup paths in the SIWC test.
    get_target_property(_cai_cli_sources cai_cli SOURCES)
    add_executable(cai_cli_provider_switch_fixture ${_cai_cli_sources} tests/cli_siwc_fixture.c)
    target_link_libraries(cai_cli_provider_switch_fixture PRIVATE cai_app_static cai_cli_web)
    cai_configure_cli_target(cai_cli_provider_switch_fixture)
    target_link_options(cai_cli_provider_switch_fixture PRIVATE
      "-Wl,--wrap=cai_siwc_login_start" "-Wl,--wrap=cai_siwc_auth_open"
      "-Wl,--wrap=cai_client_open" "-Wl,--wrap=cai_client_open_deferred_auth")
    add_test(NAME cai_cli_provider_switch COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_provider_switch_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_provider_switch_fixture>")
    add_test(NAME cai_cli_inference_transport COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_inference_transport_test.sh"
      "$<TARGET_FILE:cai_cli>")
    set_tests_properties(cai_cli_inference_transport PROPERTIES
      TIMEOUT 45 LABELS "cli;local;offline")
    set_tests_properties(cai_cli_siwc cai_cli_provider_switch PROPERTIES
      TIMEOUT 60 LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>")
    add_executable(cai_cli_login_response_test tests/cli_login_response_test.c)
    target_link_libraries(cai_cli_login_response_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_login_response_test)
    target_compile_options(cai_cli_login_response_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_login_response COMMAND cai_cli_login_response_test)
    set_tests_properties(cai_cli_login_response PROPERTIES TIMEOUT 3)
    add_test(NAME cai_cli_modes
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_modes_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    add_test(NAME cai_cli_terminal
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_terminal_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_terminal PROPERTIES TIMEOUT 60)
    foreach(_cai_url_protocol responses chat_completions)
      add_test(NAME cai_cli_url_wrapping_${_cai_url_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_url_wrapping_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_cai_url_protocol}")
      set_tests_properties(cai_cli_url_wrapping_${_cai_url_protocol}
        PROPERTIES TIMEOUT 30)
    endforeach()
    add_test(NAME cai_cli_commands
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_commands_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_commands PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_terminal_handoff
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_terminal_handoff_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_terminal_handoff PROPERTIES TIMEOUT 45)
    add_executable(cai_cli_prompt_history_test tests/cli_prompt_history_test.c
      cli/identity.c cli/replay.c cli/pouch_stream.c cli/error.c cli/log.c cli/log_environment.c
      cli/journal_projection.c cli/transcript.c)
    target_link_libraries(cai_cli_prompt_history_test PRIVATE cai_static lockdc::static)
    cai_configure_cli_target(cai_cli_prompt_history_test)
    cai_cli_use_storage_fixture(cai_cli_prompt_history_test)
    target_compile_options(cai_cli_prompt_history_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_prompt_history COMMAND cai_cli_prompt_history_test
      "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(cai_cli_prompt_history PROPERTIES TIMEOUT 10)
    add_test(NAME cai_cli_history
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_history_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_prompt_history_test>")
    set_tests_properties(cai_cli_history PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_draft_quit COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_draft_quit_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>" "$<TARGET_FILE:cai_cli_prompt_history_test>")
    set_tests_properties(cai_cli_draft_quit PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_yolo COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_yolo_test.sh" "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_yolo PROPERTIES TIMEOUT 15)
    add_test(NAME cai_cli_delete COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_delete_test.sh" "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_delete PROPERTIES TIMEOUT 20)
    foreach(_compact_protocol responses chat_completions)
      add_test(NAME cai_cli_compact_${_compact_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_compact_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_compact_protocol}")
      set_tests_properties(cai_cli_compact_${_compact_protocol} PROPERTIES TIMEOUT 30)
    endforeach()
    add_executable(cai_cli_pouch_delete_test tests/cli_pouch_delete_test.c)
    target_link_libraries(cai_cli_pouch_delete_test PRIVATE cai_cli_support)
    cai_configure_cli_target(cai_cli_pouch_delete_test)
    target_compile_options(cai_cli_pouch_delete_test PRIVATE -UNDEBUG)
    add_test(NAME cai_cli_pouch_delete COMMAND cai_cli_pouch_delete_test "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(cai_cli_pouch_delete PROPERTIES TIMEOUT 5)
    foreach(_steering_protocol responses chat_completions)
      add_test(NAME cai_cli_queue_policy_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_queue_policy_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_queue_policy_${_steering_protocol} PROPERTIES TIMEOUT 10)
      add_test(NAME cai_cli_queue_edit_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_queue_edit_test.sh"
        "$<TARGET_FILE:cai_cli>" "${_steering_protocol}")
      set_tests_properties(cai_cli_queue_edit_${_steering_protocol} PROPERTIES TIMEOUT 30)
      add_test(NAME cai_cli_yolo_live_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_yolo_live_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_yolo_live_${_steering_protocol} PROPERTIES TIMEOUT 20)
      add_test(NAME cai_cli_command_queue_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_command_queue_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_command_queue_${_steering_protocol}
        PROPERTIES TIMEOUT 20)
      add_test(NAME cai_cli_execution_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_execution_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_execution_${_steering_protocol} PROPERTIES TIMEOUT 15)
      add_test(NAME cai_cli_subagent_replay_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_subagent_replay_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_subagent_replay_${_steering_protocol}
        PROPERTIES TIMEOUT 20)
      add_test(NAME cai_cli_steering_seam_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_steering_seam_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}" worker)
      set_tests_properties(cai_cli_steering_seam_${_steering_protocol}
        PROPERTIES TIMEOUT 30)
      add_test(NAME cai_cli_theme_steer_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_theme_steer_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_theme_steer_${_steering_protocol}
        PROPERTIES TIMEOUT 10)
      add_test(NAME cai_cli_idle_steer_${_steering_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_idle_steer_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_steering_protocol}")
      set_tests_properties(cai_cli_idle_steer_${_steering_protocol}
        PROPERTIES TIMEOUT 10)
    endforeach()
    add_test(NAME cai_cli_reasoning_presentation
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_reasoning_presentation_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_reasoning_presentation PROPERTIES TIMEOUT 45)
    add_test(NAME cai_cli_notices
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_notices_test.sh"
        "$<TARGET_FILE:cai_cli_startup_fixture>")
    set_tests_properties(cai_cli_notices PROPERTIES TIMEOUT 30)
    add_test(NAME cai_cli_goal
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_goal_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_goal PROPERTIES TIMEOUT 45)
    foreach(_get_goal_protocol responses chat_completions)
      add_test(NAME cai_cli_get_goal_${_get_goal_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_get_goal_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_get_goal_protocol}")
      set_tests_properties(cai_cli_get_goal_${_get_goal_protocol} PROPERTIES TIMEOUT 10)
    endforeach()
    foreach(_goal_protocol responses chat_completions)
      add_test(NAME cai_cli_goal_resume_${_goal_protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_goal_resume_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_goal_protocol}")
      set_tests_properties(cai_cli_goal_resume_${_goal_protocol} PROPERTIES TIMEOUT 20)
      foreach(_goal_mode interactive batch)
        add_test(NAME cai_cli_goal_pursuit_${_goal_protocol}_${_goal_mode}
          COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_goal_pursuit_test.sh"
            "$<TARGET_FILE:cai_cli_mock_fixture>" "${_goal_protocol}" "${_goal_mode}")
        set_tests_properties(cai_cli_goal_pursuit_${_goal_protocol}_${_goal_mode}
          PROPERTIES TIMEOUT 30)
      endforeach()
    endforeach()
    add_test(NAME cai_cli_goal_disabled
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_goal_disabled_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_goal_disabled PROPERTIES TIMEOUT 10)
    add_test(NAME cai_cli_send_message COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_send_message_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_send_message PROPERTIES TIMEOUT 10)
    add_test(NAME cai_cli_messages_scheduled COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_messages_scheduled_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_messages_scheduled PROPERTIES TIMEOUT 20)
    foreach(protocol responses chat_completions)
      add_test(NAME cai_cli_context_${protocol} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_context_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${protocol}")
      set_tests_properties(cai_cli_context_${protocol} PROPERTIES LABELS "cli;local;offline" TIMEOUT 35)
    endforeach()
    foreach(_reasoning_protocol responses chat_completions)
      foreach(_reasoning_case persistence unsupported interactive)
        add_test(NAME cai_cli_reasoning_tool_${_reasoning_protocol}_${_reasoning_case}
          COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_reasoning_tool_test.sh"
            "$<TARGET_FILE:cai_cli_mock_fixture>" "${_reasoning_protocol}" "${_reasoning_case}")
        set_tests_properties(cai_cli_reasoning_tool_${_reasoning_protocol}_${_reasoning_case}
          PROPERTIES TIMEOUT 15)
      endforeach()
    endforeach()
    add_test(NAME cai_cli_reasoning_catalog COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_reasoning_catalog_test.sh"
      "$<TARGET_FILE:cai_cli_settings_fixture>")
    set_tests_properties(cai_cli_reasoning_catalog PROPERTIES TIMEOUT 5)
    add_test(NAME cai_cli_catalog_empty_choices
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_catalog_empty_choices_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_catalog_empty_choices PROPERTIES TIMEOUT 10)
    add_test(NAME cai_cli_shell
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_shell_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_shell PROPERTIES TIMEOUT 45)
    foreach(_live_shell_mode native embed)
      if(_live_shell_mode STREQUAL "native")
        set(_live_shell_target cai_cli)
      else()
        set(_live_shell_target cai_cli_mock_fixture)
      endif()
      add_test(NAME cai_cli_live_shell_${_live_shell_mode}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_live_shell_test.sh"
          "$<TARGET_FILE:${_live_shell_target}>" "$<TARGET_FILE:cai_cli_terminal_owner_control>")
      set_tests_properties(cai_cli_live_shell_${_live_shell_mode} PROPERTIES TIMEOUT 30)
    endforeach()
    add_test(NAME cai_cli_tool_display
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_tool_display_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_tool_display PROPERTIES TIMEOUT 60)
    foreach(_draft_case editing approvals)
      add_test(NAME cai_cli_draft_actions_${_draft_case} COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_draft_actions_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>" "${_draft_case}")
      set_tests_properties(cai_cli_draft_actions_${_draft_case} PROPERTIES
        LABELS "cli;local;offline" TIMEOUT 15)
    endforeach()
    add_test(NAME cai_cli_terminal_failures
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_terminal_failures_test.sh"
        "$<TARGET_FILE:cai_cli_mock_fixture>")
    set_tests_properties(cai_cli_terminal_failures PROPERTIES TIMEOUT 60)
    foreach(_policy_protocol responses chat_completions)
      add_test(NAME cai_cli_policy_diagnostic_${_policy_protocol}
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_policy_diagnostic_test.sh"
          "$<TARGET_FILE:cai_cli_mock_fixture>" "${_policy_protocol}")
      set_tests_properties(cai_cli_policy_diagnostic_${_policy_protocol}
        PROPERTIES TIMEOUT 45)
    endforeach()
    add_test(NAME cai_cli_lockd_endpoint
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_lockd_endpoint_test.sh"
        "$<TARGET_FILE:cai_cli>")
    add_test(NAME cai_cli_package_layout
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_package_layout_test.sh"
        "${CMAKE_CURRENT_BINARY_DIR}")
    get_property(_cai_cli_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    list(FILTER _cai_cli_targets INCLUDE REGEX "^cai_cli($|_)|^cai_terminal_peer$")
    add_custom_target(cai_cli_tests DEPENDS ${_cai_cli_targets})
    add_dependencies(cai_cli_tests cai_stored_agents_test)
    add_dependencies(cai_cli_tests cai_instruction_writer_test)
    add_dependencies(cai_cli_tests cai_handover_test)
    add_dependencies(cai_cli_tests cai_network_test)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      add_dependencies(cai_cli_tests cai_handover_capture_test)
    endif()
    if(TARGET cai_app_server_tests)
      add_dependencies(cai_cli_tests cai_app_server_tests)
    endif()
    add_dependencies(cai_cli_tests cai_batch_document_test cai_log_environment_test cai_app_test cai_status_wire_test cai_status_host_test cai_transcript_test cai_transcript_wire_test cai_transcript_store_test cai_app_client_test cai_input_socket_test cai_app_controller_test cai_input_wire_test cai_app_home_test cai_app_mcp_environment_test cai_app_status_test cai_app_host cai_app_worker_stack_host cai_app_run_terminal_host cai_app_controls_host cai_app_startup_goal_test cai_app_utility_stop_test cai_kanban_test cai_chrome_client_fixture)
    # Tests consume this public client host too. Keep its statically linked
    # protocol/presenter in step with the owner in targeted CLI builds.
    add_dependencies(cai_cli_tests cai_app_terminal_host cai_app_utility_host
      cai_transcript_selection_test cai_line_input_test cai_plain_feed_test cai_presenter_test cai_app_existing_host)
    if(TARGET cai_app_client_shared)
      add_dependencies(cai_cli_tests cai_app_client_shared)
    endif()
    add_test(NAME cai_cli_kanban COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/cli_kanban_test.sh"
      "$<TARGET_FILE:cai_cli_mock_fixture>")
    get_property(_cai_cli_tests DIRECTORY PROPERTY TESTS)
    list(FILTER _cai_cli_tests INCLUDE REGEX "^cai_cli_")
    set_tests_properties(${_cai_cli_tests} PROPERTIES LABELS "cli;local;offline"
      ENVIRONMENT "CAI_TERMINAL_PEER=$<TARGET_FILE:cai_terminal_peer>;CAI_TEST_PYTHON=${CAI_TEST_PYTHON};CAI_TEST_JQ=${CAI_TEST_JQ};CAI_TEST_TMUX=${CAI_TEST_TMUX}")
    set_property(TEST cai_cli_bootstrap cai_cli_help_source APPEND PROPERTY LABELS unit)
    foreach(_cai_cli_test IN LISTS _cai_cli_tests)
      get_test_property(${_cai_cli_test} TIMEOUT _cai_cli_timeout)
      if(NOT _cai_cli_timeout)
        set_tests_properties(${_cai_cli_test} PROPERTIES TIMEOUT 90)
      endif()
    endforeach()
  endif()
