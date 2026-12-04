module;

#include <filesystem>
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

auto FileSystem::open(StringLiteral path, bool must_exist) noexcept -> std::expected<File*, FileLoadErrorType>
{
  auto it = _files.find(path.id());
  if (it != _files.end() && it->second._handle != INVALID_HANDLE_VALUE)
  {
    if (!must_exist && !it->second._access_flag.contains(File::Access::write))
      return std::unexpected(FileLoadError::open_failed{
        std::format("Could not open '{}' for writing because it is already open read-only", path.view()) });
    return &it->second;
  }

  if (!must_exist)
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
  auto& file = entry->second;
  auto opened = must_exist
    ? file.init(path.view(), File::Access::read, File::Share::read, File::Dispostion::open_existing)
    : file.init(path.view(), File::Access::read | File::Access::write, File::Share::read, File::Dispostion::open_always);
  if (!opened && inserted) _files.erase(entry);
  return opened;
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
  err_if(!is_complete(), "failed to write file, is still running in iocp");

  auto file_size = FILE_END_OF_FILE_INFO{};
  file_size.EndOfFile.QuadPart = static_cast<LONGLONG>(data.size());
  err_if(!SetFileInformationByHandle(_handle, FileEndOfFileInfo, &file_size, sizeof(file_size)),
    "failed to resize file");

  g_iocp.write(_handle, data);
  _size       = data.size();
  _needs_read = true;
  return true;
}

auto File::append(std::span<uint8 const> data) noexcept -> bool
{
  assert(_handle != INVALID_HANDLE_VALUE);
  err_if(!is_complete(), "failed to append file, is still running in iocp");
  g_iocp.write(_handle, data, _size);
  _size       = _size + data.size();
  _needs_read = true;
  return true;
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
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
      return std::unexpected(FileLoadError::unexist{});
    auto const cause = std::error_code{ static_cast<int>(error), std::system_category() };
    return std::unexpected(FileLoadError::open_failed{
      std::format("Could not open '{}': {}", _path, cause.message()) });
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
  _last_write_time = last_write_time;

  return this;
}

auto File::async_read() noexcept -> Task<File*>
{
  read();
  co_await await();
  co_return this;
}

void File::read() noexcept
{
  assert(_handle != INVALID_HANDLE_VALUE && _access_flag.contains(Access::read));
  err_if(!is_complete(), "failed to read file, is still running in iocp");

  auto last_write_time = fs::last_write_time(_path);
  err_if(_data && last_write_time == _last_write_time, "failed to read file {}, the file is not updated. Do not read again", _path);
  _last_write_time = last_write_time;

  _size = get_size();
  if (_size != 0)
  {
    _data = std::make_unique_for_overwrite<uint8[]>(_size);
    g_iocp.read(_handle, { _data.get(), _size });
  }
}

auto File::get_size() const noexcept -> uint64
{
  assert(_handle != INVALID_HANDLE_VALUE);
  auto li = LARGE_INTEGER{};
  err_if(!GetFileSizeEx(_handle, &li), "failed to get size of file {}", _path);
  return static_cast<uint64>(li.QuadPart);
}

void File::destroy() noexcept
{
  close();
  _data.reset();
  _size            = {};
  _last_write_time = {};
  _needs_read      = false;
}

void File::close() noexcept
{
  if (_handle != INVALID_HANDLE_VALUE)
  {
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
