export module vectext;
export import rstd;
export import :types;
export import :boundaries;
export import :layout;
export import :font;
#if __is_target_environment(android)
export import :platform.android_runtime;
#endif
