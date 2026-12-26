export module tk.ui:scrollbar;

import tk.base;
import tk.clock;
import tk.string_id;
import tk.ui.color;

export namespace tk::ui {

enum class ScrollbarAxis { vertical, horizontal };

struct ScrollbarConfig
{
private:
  static constexpr auto thumb_rgb                  = 0x959da5u;
  static constexpr auto default_thumb_color        = Color::rgb(thumb_rgb, 0.2f);
  static constexpr auto default_thumb_hover_color  = Color::rgb(thumb_rgb, 0.26666668f);
  static constexpr auto default_thumb_active_color = Color::rgb(thumb_rgb, 0.53333336f);

public:
  float        thickness{ 12.f };
  float        min_thumb_length{ 14.f };
  Color        track_color{ color::transparent };
  Color        thumb_color{ default_thumb_color };
  Color        thumb_hover_color{ default_thumb_hover_color };
  Color        thumb_active_color{ default_thumb_active_color };
  float        idle_thumb_opacity{}; // Multiplier for the thumb alpha after fade-out.
  Microseconds reveal_duration{ 80ms };
  Microseconds hide_duration{ 350ms };
  Microseconds darken_duration{ 80ms };
  Microseconds lighten_duration{ 180ms };
};

// Draw a scrollbar with a unique name in the current ID scope. All sizes and
// offset are in UI units. Offsets increase downward or rightward.
// Clicking the track centers the thumb under the pointer. Pass area_hovered
// to reveal the bar while the pointer is over the associated scrollable area.
// The control hides when the content fits. Returns whether offset changed.
auto scrollbar(StringID name, float2 pos, float track_length, float viewport_size, float content_size,
  float& offset, ScrollbarAxis axis = ScrollbarAxis::vertical, ScrollbarConfig const& cfg = {},
  bool area_hovered = false) noexcept -> bool;

}
