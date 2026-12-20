module;

#include <filesystem>
#include <vector>
#include <format>
#include <limits>
#include <utility>
#include <coroutine>
#include <cassert>
#include <span>
#include <expected>

#include <windows.h>

module tk.file_system;

import tk.error_handling;

namespace fs = std::filesystem;

namespace tk {

void FileSystem::destroy() noexcept
{
  for (auto& [id, file] : _files)
    file.destroy();
  _files.clear();
}

auto FileSystem::exists(std::string_view path) noexcept -> bool
{
  auto error = std::error_code{};
  return fs::exists(path, error);
}

auto FileSystem::create_directories(std::string_view path) noexcept -> std::error_code
{
  auto error = std::error_code{};
  fs::create_directories(path, error);
  return error;
}

auto FileSystem::open(StringLiteral path, Flag<File::Access> access, Flag<File::Share> share) noexcept -> std::expected<File*, FileLoadErrorType>
{
  auto it = _files.find(path.id());
  if (it != _files.end() && it->second._handle != INVALID_HANDLE_VALUE)
  {
    auto& file = it->second;
    if ((file._access_flag & access) != access || file._share_flag != share)
      return std::unexpected(FileLoadError::open_failed{
        std::format("File '{}' is already open with incompatible access or sharing flags", path.view()) });
    return &file;
  }

  auto const writable = access.contains(File::Access::write);
  if (writable)
  {
    auto const parent = fs::path(path.view()).parent_path();
    if (!parent.empty())
    {
      auto const directory = parent.string();
      if (auto const error = create_directories(directory))
        return std::unexpected(FileLoadError::open_failed{
          std::format("Could not create directory '{}': {}", directory, error.message()) });
    }
  }
  auto [entry, inserted] = _files.try_emplace(path.id());
  auto const disposition = writable ? File::Dispostion::open_always : File::Dispostion::open_existing;
  auto opened = entry->second.init(path.view(), access, share, disposition);
  if (!opened && inserted) _files.erase(entry);
  return opened;
}

auto File::lock(FileLock mode) noexcept -> Task<FileLockGuard>
{
  err_if(_lock.has_value() || !is_complete(), "File '{}' is already locked or busy", _path);
  _lock = mode;
  g_iocp.lock_file(_handle, mode == FileLock::exclusive);
  co_await await();
  // Other writers may have appended while this request waited.
  refresh_size();
  co_return FileLockGuard{ *this };
}

FileLockGuard::FileLockGuard(FileLockGuard&& other) noexcept
  : _file(std::exchange(other._file, nullptr))
{}

FileLockGuard::~FileLockGuard() noexcept
{
  if (!_file) return;
  err_if(!_file->is_complete(), "Cannot release a lock during file I/O");
  err_if(!UnlockFile(_file->_handle, 0, 0, MAXDWORD, MAXDWORD), "Failed to unlock file");
  _file->_lock.reset();
}

auto File::read(uint64 offset) noexcept -> Task<std::vector<uint8>>
{
  err_if(!is_complete(), "Cannot read a busy file");
  if (!_lock) refresh_size();
  err_if(offset > _size, "Read offset exceeds file size");
  auto bytes = std::vector<uint8>(_size - offset);
  g_iocp.read(_handle, bytes, offset);
  co_await await();
  co_return std::move(bytes);
}

File::~File() noexcept
{
  close();
}

void File::release_data() noexcept
{
  close();
  _data.reset();
}

auto File::is_updated() const noexcept -> bool
{
  assert(!_path.empty()); 
  auto error = std::error_code{};
  auto const last_write_time = fs::last_write_time(_path, error);
  return error || _last_write_time != last_write_time;
}

auto File::write(std::span<uint8 const> data) noexcept -> bool
{
  assert(_handle != INVALID_HANDLE_VALUE);
  err_if(_lock == FileLock::shared, "Cannot write under a shared lock");
  err_if(!is_complete(), "failed to write file, is still running in iocp");

  auto file_size = FILE_END_OF_FILE_INFO{};
  file_size.EndOfFile.QuadPart = static_cast<LONGLONG>(data.size());
  err_if(!SetFileInformationByHandle(_handle, FileEndOfFileInfo, &file_size, sizeof(file_size)),
    "failed to resize file");

  g_iocp.write(_handle, data);
  // The input span can refer to _data. IOCP owns its copy at this point.
  _data.reset();
  _size = data.size();
  return true;
}

auto File::append(std::span<uint8 const> data) noexcept -> Task<>
{
  return append(std::vector<uint8>(data.begin(), data.end()));
}

auto File::append(std::vector<uint8> data) noexcept -> Task<>
{
  err_if(_lock == FileLock::shared, "Cannot append under a shared lock");
  err_if(!is_complete(), "Cannot append to a busy file");
  if (!_lock) refresh_size();
  if (data.empty()) co_return;
  auto const new_size = _size + data.size();
  g_iocp.write(_handle, std::move(data), _size);
  _data.reset();
  co_await await();
  _size = new_size;
}

auto File::init(std::string_view path, Flag<Access> access, Flag<Share> share, Dispostion disposition) noexcept -> std::expected<File*, FileLoadErrorType>
{
  assert(_handle == INVALID_HANDLE_VALUE);

  _path = path;
  _handle = CreateFileA(_path.c_str(), access.to<DWORD>(), share.to<DWORD>(), nullptr, static_cast<DWORD>(disposition),
    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
  if (_handle == INVALID_HANDLE_VALUE)
  {
    auto const error = GetLastError();
    if ((disposition == Dispostion::open_existing || disposition == Dispostion::truncate_existing) &&
        (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND))
      return std::unexpected(FileLoadError::unexist{});
    auto const cause = std::error_code{ static_cast<int>(error), std::system_category() };
    return std::unexpected(FileLoadError::open_failed{
      std::format("Could not open '{}': {}", _path, cause.message()), error == ERROR_SHARING_VIOLATION });
  }
  g_iocp.associate(_handle);

  auto error = std::error_code{};
  auto const last_write_time = fs::last_write_time(_path, error);
  auto size = LARGE_INTEGER{};
  if (!error && !GetFileSizeEx(_handle, &size))
    error = std::error_code{ static_cast<int>(GetLastError()), std::system_category() };
  if (error)
  {
    close();
    return std::unexpected(FileLoadError::open_failed{
      std::format("Could not read metadata for '{}': {}", _path, error.message()) });
  }

  _size            = static_cast<uint64>(size.QuadPart);
  _access_flag     = access;
  _share_flag      = share;
  _last_write_time = last_write_time;

  return this;
}

auto File::async_read() noexcept -> Task<File*>
{
  start_read();
  co_await await();
  co_return this;
}

void File::start_read() noexcept
{
  assert(_handle != INVALID_HANDLE_VALUE && _access_flag.contains(Access::read));
  err_if(!is_complete(), "failed to read file, is still running in iocp");

  if (!_lock) refresh_size();
  auto last_write_time = fs::last_write_time(_path);
  err_if(_data && last_write_time == _last_write_time, "failed to read file {}, the file is not updated. Do not read again", _path);
  _last_write_time = last_write_time;

  if (_size != 0)
  {
    _data = std::make_unique_for_overwrite<uint8[]>(_size);
    g_iocp.read(_handle, { _data.get(), _size });
  }
}

void File::refresh_size() noexcept
{
  assert(_handle != INVALID_HANDLE_VALUE);
  auto li = LARGE_INTEGER{};
  err_if(!GetFileSizeEx(_handle, &li), "failed to get size of file {}", _path);
  auto const size = static_cast<uint64>(li.QuadPart);
  if (_data && (size != _size || is_updated()))
    _data.reset();
  _size = size;
}

void File::destroy() noexcept
{
  close();
  _data.reset();
  _size            = {};
  _last_write_time = {};
}

void File::close() noexcept
{
  if (_handle != INVALID_HANDLE_VALUE)
  {
    err_if(_lock.has_value(), "Cannot close a locked file");
    g_iocp.wait(_handle);
    err_if(!CloseHandle(_handle), "failed to close file handle");
    _handle = INVALID_HANDLE_VALUE;
  }
}

auto File::is_complete() const noexcept -> bool
{
  assert(_handle != INVALID_HANDLE_VALUE);
  return g_iocp.is_complete(_handle);
}

}
