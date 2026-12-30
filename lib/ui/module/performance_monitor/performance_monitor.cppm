module;

export module tk.performance_monitor;

export import :fps;

export namespace tk::perf {

void enable() noexcept;
void disable() noexcept;
void set_frame_limit_enabled(bool enabled) noexcept;
void set_precise_pacing(bool enabled) noexcept;
void show() noexcept;

}
