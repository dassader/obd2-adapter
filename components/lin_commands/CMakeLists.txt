idf_component_register(SRCS "commands.cpp" "command_reply.cpp" "parse_frame.cpp" "schedule_commands.cpp" "schedule_query.cpp"
    INCLUDE_DIRS "include" REQUIRES lin_runtime cmd_core)
