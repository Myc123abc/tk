module;

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

module tk.ui;

import :ui.text_input;
import tk.log;
import tk.unicode;

namespace tk::ui::text_edit {

void warn_clipboard_error(std::string_view operation, std::string_view function, DWORD code) noexcept
{
  if (code == ERROR_SUCCESS)
  {
    warn("Clipboard {} failed in {}. Windows did not provide an error code.", operation, function);
    return;
  }
  auto error = std::error_code{ static_cast<int>(code), std::system_category() };
  warn("Clipboard {} failed in {} (Win32 {}): {}", operation, function, code, error.message());
}

auto copy_text(HWND window, std::string_view selected) -> bool
{
  auto wide  = to_wstring(selected);
  auto bytes = (wide.size() + 1) * sizeof(wchar_t);
  if (!OpenClipboard(window))
  {
    warn_clipboard_error("copy", "OpenClipboard", GetLastError());
    return false;
  }

  auto copied = false;
  if (auto memory = GlobalAlloc(GMEM_MOVEABLE, bytes))
  {
    if (auto buffer = GlobalLock(memory))
    {
      std::memcpy(buffer, wide.c_str(), bytes);
      GlobalUnlock(memory);
      if (!EmptyClipboard())
        warn_clipboard_error("copy", "EmptyClipboard", GetLastError());
      else if (!SetClipboardData(CF_UNICODETEXT, memory))
        warn_clipboard_error("copy", "SetClipboardData", GetLastError());
      else
        copied = true;
    }
    else
      warn_clipboard_error("copy", "GlobalLock", GetLastError());

    if (!copied) GlobalFree(memory);
  }
  else
    warn_clipboard_error("copy", "GlobalAlloc", GetLastError());

  if (!CloseClipboard()) warn_clipboard_error("copy", "CloseClipboard", GetLastError());
  return copied;
}

auto read_clipboard_text(HGLOBAL memory) -> std::string
{
  auto size = GlobalSize(memory);
  if (size == 0)
  {
    warn_clipboard_error("paste", "GlobalSize", GetLastError());
    return {};
  }

  auto buffer = static_cast<wchar_t const*>(GlobalLock(memory));
  if (!buffer)
  {
    warn_clipboard_error("paste", "GlobalLock", GetLastError());
    return {};
  }

  auto value = std::string{};
  auto limit = buffer + size / sizeof(wchar_t);
  auto end   = std::find(buffer, limit, L'\0');
  if (end == limit)
    warn("Clipboard paste failed. Unicode text is missing its terminator.");
  else if (!std::in_range<int>(end - buffer))
    warn("Clipboard paste failed. Unicode text is too large to convert.");
  else if (end != buffer)
  {
    auto count = static_cast<int>(end - buffer);
    auto bytes = WideCharToMultiByte(CP_UTF8, 0, buffer, count, nullptr, 0, nullptr, nullptr);
    if (bytes == 0)
      warn_clipboard_error("paste", "WideCharToMultiByte", GetLastError());
    else
    {
      value.resize(bytes);
      if (!WideCharToMultiByte(CP_UTF8, 0, buffer, count, value.data(), bytes, nullptr, nullptr))
      {
        warn_clipboard_error("paste", "WideCharToMultiByte", GetLastError());
        value.clear();
      }
    }
  }
  GlobalUnlock(memory);
  return value;
}


auto normalize_pasted_text(std::string_view value, bool multiline, uint tab_spaces) -> std::string
{
  auto text = std::string{};
  text.reserve(value.size());
  for (auto i = 0u; i < value.size();)
  {
    auto const start = i;
    auto const cp    = next_codepoint(value, start);
    i += cp.size;
    if (cp.codepoint == '\r' && i < value.size() && value[i] == '\n') continue;
    if (cp.codepoint == '\r' || cp.codepoint == '\n' || cp.codepoint == 0x2028 || cp.codepoint == 0x2029)
      text.push_back(multiline ? '\n' : ' ');
    else if (cp.codepoint == '\t')
      text.append(tab_spaces, ' ');
    else if (cp.codepoint >= 0x20 && (cp.codepoint < 0x7f || cp.codepoint > 0x9f))
    {
      if (cp.valid)
        text.append(value.data() + start, cp.size);
      else
        text.append("\xef\xbf\xbd");
    }
  }
  return text;
}

auto paste_text(HWND window, bool multiline, uint tab_spaces) -> std::string
{
  if (!OpenClipboard(window))
  {
    warn_clipboard_error("paste", "OpenClipboard", GetLastError());
    return {};
  }

  auto value = std::string{};
  if (IsClipboardFormatAvailable(CF_UNICODETEXT))
  {
    if (auto memory = GetClipboardData(CF_UNICODETEXT))
      value = read_clipboard_text(memory);
    else
      warn_clipboard_error("paste", "GetClipboardData", GetLastError());
  }
  if (!CloseClipboard()) warn_clipboard_error("paste", "CloseClipboard", GetLastError());
  return normalize_pasted_text(value, multiline, tab_spaces);
}

}
