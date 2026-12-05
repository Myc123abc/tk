# Text Processing Pipeline

1. The public text API handles empty text and converts size, tracking, and wrapping
   limits to the internal text coordinate system.

2. Look up the parse-result cache by text and layout settings. Return the exact
   ready or pending result. Continue parsing only when there is no matching entry.

3. Resolve fonts at grapheme boundaries. Group adjacent graphemes using the same
   font into font runs.

4. Shape each font run, not each grapheme independently, preserving shaping
   context such as ligatures. Vertical text is further split by shaping
   orientation. Record glyph indices, advances, offsets, orientations, and UTF-8
   byte cluster offsets.

5. Request unavailable glyphs from the glyph store and record which ones the
   result is waiting for. Already available glyphs are reused. Other glyphs may
   come from the disk cache or require bitmap generation.

6. Record parse entries reported as containing missing glyphs. Loading a
   supporting font can invalidate these entries so the text is parsed again.

7. Initialize text metrics according to the text direction.
   - Horizontal: apply tracking, then wrapping immediately.
   - Vertical with glyph metrics available: prepare layout using actual glyph
     bounds, then apply tracking and wrapping.
   - Vertical with glyphs pending: defer layout preparation. When tracking or
     wrapping is requested, save the unmodified advances, extent, and layout
     inputs before applying provisional tracking and wrapping.

8. Cache the new parse result, even if some glyphs are still pending.
   - If ready, finalize it immediately.
   - If pending, register it for completion during updates.

9. During updates, load cached bitmaps or generate new ones, pack them into glyph
   atlases, and schedule their GPU uploads. Once every glyph required by a pending
   result is available:
   - Clear its pending-glyph set.
   - For vertical text, restore saved advances and extent if present, prepare
     layout using actual glyph bounds, and reapply saved tracking and wrapping.
   - Finalize the result and remove it from the generating set.

## Finalization

`finalize()` measures glyph bitmap bounds at their final positions. When color
or sideways glyphs require bounds adjustment, it combines those bounds with the
logical layout bounds, normalizes the layout origin, and updates the extent,
layout offset, horizontal ascender, and cached bounding rectangle.

Ordinary monochrome upright text usually requires no adjustment in this step.
Finalization does not shape text, generate bitmaps, apply tracking, or wrap lines.

## Public API Results and Rendering

The public text API returns scaled extent and ascender values for the requested
layout. These values can be provisional while glyphs are pending. The
bounding-rectangle API returns no rectangle while its result is pending.

Horizontal draw commands emit available glyphs and use the shaped advances to
reserve space for pending glyphs. Vertical text waits for its final ink-based
layout before drawing. The named text overload and text inputs can temporarily
draw the last ready layout for the same UI ID. The cache is scoped to the window
and empty text clears its entry.
