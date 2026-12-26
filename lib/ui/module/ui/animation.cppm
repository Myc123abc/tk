export module tk.ui:animation;

import :tween;
import tk.clock;
import tk.ui.color;
import tk.string_id;

export namespace tk::ui {

/**
 * get lerp color
 * @param x begin of color
 * @param y end of color
 * @return lerp color
 */
auto lerp(Color x, Color y, float v) noexcept -> float4;

/**
 * get lerp value of two points
 * @return lerp value
 */
auto lerp(float2 x, float2 y, float v) noexcept -> float2;

/**
 * get a lerp value in ping pong
 * @param name unique global name
 * @param forward_dur duration (us)
 * @param reverse_dur duration (us)
 * @param ease ease funcation for tween
 * @return lerp value (0.0 ~ 1.0)
 */
auto ping_pong(StringID name, bool b, Microseconds forward_dur, Microseconds reverse_dur, Tween::Ease ease = Tween::linear) noexcept -> double;
inline auto ping_pong(StringID name, bool b, Microseconds duration, Tween::Ease ease = Tween::linear) noexcept { return ping_pong(name, b, duration, duration, ease); }

// reset tween
void reset_tween(StringID name) noexcept;

}
