module;

#include <algorithm>
#include <coroutine>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <zstd.h>

module tk.compressor;

import tk.async;
import tk.error_handling;

namespace tk {

namespace {

struct ZstdFrameOffset
{
  std::size_t compressed{};
  std::size_t decompressed{};
};

auto zstd_frame_offsets(std::span<uint8 const> data) noexcept -> std::vector<ZstdFrameOffset>
{
  auto offsets   = std::vector{ ZstdFrameOffset{} };
  auto remaining = data;
  while (!remaining.empty())
  {
    auto const frame_size = ZSTD_findFrameCompressedSize(remaining.data(), remaining.size());
    err_if(static_cast<bool>(ZSTD_isError(frame_size)),
      "failed to find zstd frame size: {}", ZSTD_getErrorName(frame_size));

    auto const content_size = ZSTD_getFrameContentSize(remaining.data(), frame_size);
    err_if(content_size == ZSTD_CONTENTSIZE_UNKNOWN || content_size == ZSTD_CONTENTSIZE_ERROR,
      "failed to get zstd frame content size");

    auto const previous = offsets.back();
    err_if(content_size > std::numeric_limits<std::size_t>::max() - previous.decompressed,
      "zstd decompressed size is too large");
    remaining = remaining.subspan(frame_size);
    offsets.push_back({ data.size() - remaining.size(), previous.decompressed + static_cast<std::size_t>(content_size) });
  }
  return offsets;
}

void decode_zstd(std::span<uint8 const> input, std::span<uint8> output) noexcept
{
  auto const size = ZSTD_decompress(output.data(), output.size(), input.data(), input.size());
  err_if(static_cast<bool>(ZSTD_isError(size)), "zstd decompression failed: {}", ZSTD_getErrorName(size));
  err_if(size != output.size(), "zstd decompression size mismatch: expected {}, got {}", output.size(), size);
}

}

auto Compressor::compression_zstd(std::span<uint8 const> data, int level) const noexcept -> std::vector<uint8>
{
  auto res = std::vector<uint8>(ZSTD_compressBound(data.size()));
  auto const compressed_size = ZSTD_compress(res.data(), res.size(), data.data(), data.size(),
    std::clamp(level, zstd::min_level(), zstd::max_level()));
  err_if(static_cast<bool>(ZSTD_isError(compressed_size)),
    "Zstd compression failed: {}", ZSTD_getErrorName(compressed_size));
  res.resize(compressed_size);
  return res;
}

auto Compressor::decompression_zstd(std::span<uint8 const> data) const noexcept -> std::vector<uint8>
{
  auto res = std::vector<uint8>(zstd_frame_offsets(data).back().decompressed);
  decode_zstd(data, res);
  return res;
}

auto Compressor::decompression_zstd_parallel(std::span<uint8 const> data, std::size_t max_workers) const noexcept -> Task<std::vector<uint8>>
{
  err_if(data.empty(), "decompression input is null or empty");
  auto [offsets, result] = co_await g_thread_pool.run([data]
  {
    auto offsets = zstd_frame_offsets(data);
    auto result  = std::vector<uint8>(offsets.back().decompressed);
    return std::pair{ std::move(offsets), std::move(result) };
  });

  constexpr auto Min_Compressed_Bytes_Per_Worker = 512uz * 1024;
  auto const frame_count = offsets.size() - 1;
  auto const workers     = std::max(1uz,
    std::min({ max_workers, g_thread_pool.size(), frame_count, data.size() / Min_Compressed_Bytes_Per_Worker }));
  auto const decode = [data, output = std::span{ result }](ZstdFrameOffset first, ZstdFrameOffset last)
  {
    decode_zstd(data.subspan(first.compressed, last.compressed - first.compressed),
      output.subspan(first.decompressed, last.decompressed - first.decompressed));
  };

  auto jobs = std::vector<Task<>>{};
  jobs.reserve(workers);
  auto first = 0uz;
  for (auto lane = 1uz; lane < workers; ++lane)
  {
    // Balance compressed bytes while leaving at least one frame for each remaining worker.
    auto const target   = data.size() / workers * lane;
    auto const boundary = std::ranges::lower_bound(offsets, target, {}, &ZstdFrameOffset::compressed);
    auto const last     = std::clamp(static_cast<std::size_t>(boundary - offsets.begin()), first + 1, frame_count - (workers - lane));
    jobs.emplace_back(g_thread_pool.run([decode, begin = offsets[first], end = offsets[last]] { decode(begin, end); }));
    first = last;
  }

  jobs.emplace_back(g_thread_pool.run([decode, begin = offsets[first], end = offsets.back()] { decode(begin, end); }));
  for (auto& job : jobs)
    co_await job;
  co_return result;
}

auto zstd::max_level() noexcept -> int
{
  return ZSTD_maxCLevel();
}

auto zstd::min_level() noexcept -> int
{
  return ZSTD_minCLevel();
}

auto zstd::default_level() noexcept -> int
{
  return ZSTD_defaultCLevel();
}

}
