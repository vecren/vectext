export module vectext;
export import rstd;
export import :types;
export import :boundaries;
export import :layout;
#if !(defined(__wasm32__) && __is_target_os(unknown))
export import :font;
#endif
#if __is_target_environment(android)
export import :platform.android_runtime;
#endif
