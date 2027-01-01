![Size](https://img.shields.io/github/languages/code-size/Myc123abc/tk)

# TK
> 大変に気分がいい！

A visual novel engine designed to make visual novel creation accessible to everyone.

Is still in the early stages of development.

## TODO in Next
- [x] Reduce unnecessary swap-chain acquisition retries in multiple-window rendering.
- [x] Wake the main thread on asynchronous resource completion.
- [ ] Benchmark `Task` synchronization overhead and coroutine frame size for lightweight tasks, `co_await` chains, and `then()` callbacks. If locking is a bottleneck, evaluate a mutex-free fast path and test for races during completion and frame destruction.
- [ ] Reduce mipmap publication latency by publishing images when GPU mipmap generation completes. Measure the delay until the first frame that displays the new mipmaps.
- [ ] Whether need reserve the GPU, CPU, etc measure in commit 77c40a482a9343b4df5b1fc27ed36125aaf6f7e3

## Performance Monitor
- [ ] CPU usage
- [ ] GPU usage
- [ ] RAM usage
- [ ] GPU memory usage
- [ ] Power consumption
- [x] FPS and frame time
- [ ] Response time
- [ ] Disk I/O

## TODO
- [ ] Add more controls to the UI framework.
- [x] Add MSDF glyph cache files generation and preloading.
- [x] Add IME support.
- [ ] Add audio processing.
- [ ] Implement an audio player for testing.
- [ ] Add video processing.
- [ ] Implement a video player for testing.
- [ ] Design the visual novel runtime system.
- [ ] Implement a scripting language for creating visual novels.
- [ ] For dedicate script language, the display text should be pregenerate glyph cache file when release the game.

## Libraries
- [tk-ui](lib/ui/README.md)
- [tk-util](lib/util/README.md)
- [tk-benchmark](lib/benchmark/README.md)

## Third-Party Libraries
| Library | Link |
|--|--|
|DirectX-Headers|https://github.com/microsoft/DirectX-Headers|
|freetype|https://gitlab.freedesktop.org/freetype/freetype|
|harfbuzz|https://github.com/harfbuzz/harfbuzz|
|stb|https://github.com/nothings/stb|
|Clipper2|https://github.com/AngusJohnson/Clipper2|
|msdfgen|https://github.com/Chlumsky/msdfgen|
|xxHash|https://github.com/Cyan4973/xxHash|
|constexpr-xxh3|https://github.com/chys87/constexpr-xxh3|
|zstd|https://github.com/meta/zstd|
|libunibreak|https://github.com/adah1972/libunibreak|
|libgrapheme|https://libs.suckless.org/libgrapheme/|

## License
The following licenses are available:
* Public Domain
* MIT No Attribution
