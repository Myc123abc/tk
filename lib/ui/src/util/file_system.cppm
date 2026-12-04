module;

#include <unordered_map>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <system_error>

#include <windows.h>

export module tk.file_system;

import tk.async;
import tk.string_id;
import tk.flag;
import tk.variant;
import tk.base;
import tk.singleton;

export namespace tk {

namespace FileLoadError {
struct unexist {};
struct open_failed { std::string message; };
using Type = Variant<unexist, open_failed>;
}
using FileLoadErrorType = FileLoadError::Type;

namespace FileWriteError {
struct writing {};
using Type = Variant<writing>;
}
using FileWriteErrorType = FileWriteError::Type;

struct File
{
  friend class FileSystem;

  File() noexcept              = default;
  ~File() noexcept;
  File(File const&)            = delete;
  File& operator=(File const&) = delete;

  enum class Access : DWORD
  {
    read  = GENERIC_READ,
    write = GENERIC_WRITE,
  };

  enum class Share : DWORD
  {
    none  = 0,
    read  = FILE_SHARE_READ,
    write = FILE_SHARE_WRITE,
    del   = FILE_SHARE_DELETE,
  };

  enum class Dispostion : DWORD
  {
    create_always     = CREATE_ALWAYS,
    create_new        = CREATE_NEW,
    open_always       = OPEN_ALWAYS,
    open_existing     = OPEN_EXISTING,
    truncate_existing = TRUNCATE_EXISTING,
  };

  auto init(std::string_view path, Flag<Access> access, Flag<Share> share, Dispostion disposition) noexcept -> std::expected<File*, FileLoadErrorType>;
  void destroy() noexcept;
  void release_data() noexcept;
  auto is_updated() const noexcept -> bool;

  void read() noexcept;
  auto async_read() noexcept -> Task<File*>;
  auto write(std::span<uint8 const> data) noexcept -> bool;
  auto append(std::span<uint8 const> data) noexcept -> bool;

  template <typename T>
  auto data() const noexcept { return reinterpret_cast<T*>(_data.get()); }
  auto data() const noexcept { return _data.get(); }
  auto size() const noexcept { return _size; }

  auto await() noexcept { return g_iocp.await(_handle); }
  auto is_complete() const noexcept -> bool;

private:
  auto get_size() const noexcept -> uint64;
  void close() noexcept;

private:
  HANDLE                          _handle{ INVALID_HANDLE_VALUE };
  uint64                          _size{};
  std::unique_ptr<uint8[]>        _data;
  std::filesystem::file_time_type _last_write_time{};
  bool                            _needs_read{};
  Flag<Access>                    _access_flag;
  std::string                     _path;
};

class FileSystem : public Singleton<FileSystem>
{
public:
  void destroy() noexcept;

  static auto exists(std::string_view path) noexcept -> bool;
  static auto create_directories(std::string_view path) noexcept -> std::error_code;

  auto open(StringLiteral path, bool must_exist = false) noexcept -> std::expected<File*, FileLoadErrorType>;

private:
  std::unordered_map<StringID, File> _files;
};

auto& g_file_sys = FileSystem::instance();

}
