#pragma once

#include <cerrno>
#include <cstdio>
#include <fcntl.h>

#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#include <io.h>
#include <cstdint>
#else
#include <unistd.h>
#endif

namespace tools
{
  // Restrict newly created files without changing the process umask or truncating existing data.
  inline std::FILE* open_private_append(const char* filename, bool binary)
  {
#ifdef _WIN32
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
          L"D:P(A;;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr))
    {
      errno = EACCES;
      return nullptr;
    }
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    HANDLE handle = CreateFileA(filename, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
      &attributes, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    const DWORD error = GetLastError();
    LocalFree(descriptor);
    if (handle == INVALID_HANDLE_VALUE)
    {
      errno = error == ERROR_PATH_NOT_FOUND ? ENOENT : EACCES;
      return nullptr;
    }
    const int fd = _open_osfhandle(reinterpret_cast<std::intptr_t>(handle),
      _O_WRONLY | _O_APPEND | (binary ? _O_BINARY : _O_TEXT));
    if (fd < 0)
    {
      CloseHandle(handle);
      return nullptr;
    }
    std::FILE* file = _fdopen(fd, binary ? "ab" : "a");
#else
    const int fd = ::open(filename, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
      return nullptr;
    std::FILE* file = ::fdopen(fd, binary ? "ab" : "a");
#endif
    if (!file)
    {
      const int error_number = errno;
#ifdef _WIN32
      _close(fd);
#else
      ::close(fd);
#endif
      errno = error_number;
    }
    return file;
  }
}
