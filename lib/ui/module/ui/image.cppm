module;

#include <string_view>
#include <optional>
#include <expected>

export module tk.ui:image;

import :common;
import tk.ui.image_error;
import tk.base;
import tk.variant;
import tk.flag;

export namespace tk::ui {

// An uncached query reads the encoded file asynchronously without decoding it.
// Poll each frame. Drawing when dimensions become available reuses the read.
auto image_extent(std::string_view path) noexcept -> std::expected<float2, ImageLoadErrorType>;

struct ImageConfig
{
  struct Blur
  {
    float sigma{};
    uint  cnt{};
  };
  struct Rounding
  {
    float            radius{};
    Flag<CornerFlag> flags{};
  };
  Variant<Blur>           blur_cfg;
  std::optional<Rounding> rounding_cfg;

  ImageConfig(Blur blur, float radius = {}, Flag<CornerFlag> flags = {}) noexcept
    : blur_cfg(blur), rounding_cfg({ radius, flags }) {}
};

/**
 * display image
 * @param cfg can use for blur image
 * @return false if image is unexist, or loading, or load failed
 */
auto image(std::string_view path, float2 left_top, float2 right_bottom, uint8 alpha = 0xff, std::optional<ImageConfig> cfg = {}) noexcept -> std::expected<void, ImageLoadErrorType>;

/**
 * Queue an image for loading. Keep calling tk::update() and poll this function.
 * Success includes completion of any explicitly requested mipmaps.
 */
auto load_image(std::string_view path, bool generate_mipmaps = false) noexcept -> std::expected<void, ImageLoadErrorType>;

}
