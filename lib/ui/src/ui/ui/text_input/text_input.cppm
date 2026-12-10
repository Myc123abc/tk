module;

#include <windows.h>

#include <deque>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

module tk.ui:ui.text_input;

import :text;
import tk.base;
import tk.rect;
import tk.ui.input_system;
import tk.ui.text.handle;

namespace tk::ui::text_edit {

struct EditState
{
  EditState();
  ~EditState();
  auto operator=(EditState&&) -> EditState&;

  struct Selection
  {
    uint            caret{};
    uint            anchor{};
    TextStyleRanges styles;
  };

  Selection             current;
  size_t                text_revision{};
  float2                scroll{};
  std::optional<size_t> caret_row;
  std::optional<float>  preferred_x;
  bool                  dragging{};

  auto grapheme_offsets(std::string_view value) noexcept -> std::vector<uint> const&;

  auto word_offsets(std::string_view value) noexcept -> std::vector<uint> const&;

  void replace(std::string& value, uint first, uint last, std::string_view replacement);

  void restore(std::string& value, bool forward);

  void set_styles(TextStyleRanges const& styles);
  auto undo_text_bytes() const noexcept -> size_t;

private:
  struct EditDelta
  {
    uint        first{};
    std::string removed;
    std::string inserted;
    Selection   previous;
  };

  void invalidate_offsets() noexcept;
  static void save(std::deque<EditDelta>& history, EditDelta delta);

  std::deque<EditDelta> _undo;
  std::deque<EditDelta> _redo;
  std::vector<uint>    _grapheme_offsets;
  std::vector<uint>    _word_offsets;
};

struct AreaStop
{
  uint  byte{};
  float x{};
};

struct AreaRow
{
  float                 top{};
  float                 height{};
  std::vector<AreaStop> stops;
};

struct AreaParagraph
{
  float                 top{};
  float                 bottom{};
  TextParseResultHandle handle;
  uint64                text_id{};
};

struct AreaLayout
{
  std::vector<AreaParagraph> paragraphs;
  std::vector<AreaRow>       rows;
  float2                     extent;

  auto row_at(float y) const noexcept -> size_t;
  auto row_for(uint byte, std::optional<size_t> hint) const noexcept -> size_t;
};

auto normalize_pasted_text(std::string_view value, bool multiline, uint tab_spaces) -> std::string;
auto copy_text(HWND window, std::string_view selected) -> bool;
auto paste_text(HWND window, bool multiline, uint tab_spaces) -> std::string;
auto styles_after_replace(TextStyleRanges const& current, std::span<uint const> offsets, uint first, uint last, uint inserted_end) -> TextStyleRanges;
void edit(EditState& state, std::string& value, InputSystem::TextEvent const& event, HWND window, bool multiline, uint tab_spaces);

struct InputLineLayout
{
  std::vector<float> positions;
  float              height{};
};

auto make_input_line_layout(std::string const& value, std::vector<uint> const& offsets, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> InputLineLayout;
auto nearest_stop(AreaRow const& row, float x) noexcept -> AreaStop;
auto stop_x(AreaRow const& row, uint byte) noexcept -> float;
auto area_selection_rects(AreaLayout const& layout, uint2 selection, float2 origin, Rect clip, float newline_width, float underline = 0.f) -> std::vector<Rect>;
auto make_area_layout(std::string_view value, float size, TextConfig const& cfg, std::span<TextStyleRange const> styles) noexcept -> AreaLayout;
void move_area_caret(EditState& state, std::string_view value, InputSystem::TextEvent const& event, AreaLayout const& layout);

}
