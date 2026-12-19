function(add_mcp_feature_plugin plugin_name source_file)
  add_library(${plugin_name} SHARED "${source_file}")
  target_compile_features(${plugin_name} PRIVATE cxx_std_20)
  target_link_libraries(${plugin_name}
    PRIVATE
      mcp_sdk
      nlohmann_json::nlohmann_json
  )
  set_target_properties(${plugin_name} PROPERTIES OUTPUT_NAME "${plugin_name}")
endfunction()

add_mcp_feature_plugin(mcp_prompts_provider PromptsPlugin.cpp)
add_mcp_feature_plugin(mcp_tasks_provider TasksPlugin.cpp)
add_mcp_feature_plugin(mcp_elicitation_provider ElicitationPlugin.cpp)
add_mcp_feature_plugin(mcp_sampling_provider SamplingPlugin.cpp)
add_mcp_feature_plugin(mcp_roots_provider RootsPlugin.cpp)
add_mcp_feature_plugin(mcp_completion_provider CompletionPlugin.cpp)
add_mcp_feature_plugin(mcp_subscriptions_provider SubscriptionsPlugin.cpp)
