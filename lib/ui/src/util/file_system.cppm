module;

#include <atomic>
#include <mutex>
#include <unordered_map>
#include <string_view>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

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
struct open_failed
{
  std::string message;
  bool sharing_violation{};
};
using Type = Variant<unexist, open_failed>;
}
using FileLoadErrorType = FileLoadError::Type;

namespace FileWriteError {
struct writing {};
using Type = Variant<writing>;
}
using FileWriteErrorType = FileWriteError::Type;

enum class FileLock { shared, exclusive };
struct File;

// The file must outlive its guard. Finish each IOCP request before unlocking.
class FileLockGuard
{
  friend struct File;
  explicit FileLockGuard(File& file) noexcept : _file(&file) {}

public:
  FileLockGuard(FileLockGuard&& other) noexcept;
  FileLockGuard(FileLockGuard const&) = delete;
  auto operator=(FileLockGuard const&) -> FileLockGuard& = delete;
  ~FileLockGuard() noexcept;

private:
  File* _file;
};

struct File
{
  friend class FileLockGuard;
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

  auto writable() const noexcept -> bool { return _access_flag.contains(Access::write); }

  // Callers serialize operations on a handle. Locks coordinate separate processes.
  [[nodiscard]] auto lock(FileLock mode) noexcept -> Task<FileLockGuard>;
  // Read from offset through EOF into caller-owned storage.
  [[nodiscard]] auto read(uint64 offset = 0) noexcept -> Task<std::vector<uint8>>;
  // Start an in-place read for clients that poll is_complete().
  void start_read() noexcept;
  auto async_read() noexcept -> Task<File*>;
  auto write(std::span<uint8 const> data) noexcept -> bool;
  [[nodiscard]] auto append(std::span<uint8 const> data) noexcept -> Task<>;
  [[nodiscard]] auto append(std::vector<uint8> data) noexcept -> Task<>;

  template <typename T>
  auto data() const noexcept { return reinterpret_cast<T*>(_data.get()); }
  auto data() const noexcept { return _data.get(); }
  auto size() const noexcept { return _size; }

  auto await() noexcept { return g_iocp.await(_handle); }
  auto is_complete() const noexcept -> bool;

private:
  void refresh_size() noexcept;
  void close() noexcept;

private:
  enum class State { closed, opening, open, reading };
  std::atomic<State>              _state{ State::closed };
  HANDLE                          _handle{ INVALID_HANDLE_VALUE };
  uint64                          _size{};
  std::unique_ptr<uint8[]>        _data;
  std::filesystem::file_time_type _last_write_time{};
  Flag<Access>                    _access_flag;
  Flag<Share>                     _share_flag;
  std::optional<FileLock>         _lock;
  std::string                     _path;
};

using FileLoadTask = Task<std::expected<File*, FileLoadErrorType>>;

class FileSystem : public Singleton<FileSystem>
{
public:
  void destroy() noexcept;

  static auto exists(std::string_view path) noexcept -> bool;
  static auto create_directories(std::string_view path) noexcept -> std::error_code;

  // Compatible handles are returned inline. A new open resumes on a worker.
  [[nodiscard]] auto open(StringLiteral path, Flag<File::Access> access, Flag<File::Share> share) noexcept -> FileLoadTask;
  [[nodiscard]] auto open(StringLiteral path, bool must_exist = false) noexcept
  {
    if (must_exist) return open(path, File::Access::read, File::Share::read);
    return open(path, File::Access::read | File::Access::write, File::Share::read);
  }

private:
  std::mutex                         _mutex;
  std::unordered_map<StringID, File> _files;
};

auto& g_file_sys = FileSystem::instance();

}
