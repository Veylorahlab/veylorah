// Directory-relative operations for atomic Windows wallet writes.
#pragma once
#include <windows.h>
#include <winternl.h>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace wallet_winfile
{
  template<class F> inline F native(const char* name)
  {
    return reinterpret_cast<F>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name));
  }

  inline DWORD win_error(NTSTATUS status)
  {
    using convert = ULONG (NTAPI *)(NTSTATUS);
    static const auto fn = native<convert>("RtlNtStatusToDosError");
    return fn ? fn(status) : ERROR_PROC_NOT_FOUND;
  }

  inline bool valid_leaf(const std::wstring& leaf)
  {
    return !leaf.empty() && leaf.size() <= 32767 && leaf != L"." && leaf != L".." &&
      leaf.find_first_of(L"/\\:") == std::wstring::npos && leaf.find(L'\0') == std::wstring::npos;
  }

  // Create relative to the checked directory handle. Do not reopen the parent by name.
  inline DWORD create(HANDLE directory, const std::wstring& leaf, PSECURITY_DESCRIPTOR acl, HANDLE& file)
  {
    using create_fn = NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
      PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
    static const auto fn = native<create_fn>("NtCreateFile");
    if (!fn) return ERROR_PROC_NOT_FOUND;
    if (!valid_leaf(leaf)) return ERROR_INVALID_NAME;
    UNICODE_STRING name{};
    name.Length = name.MaximumLength = static_cast<USHORT>(leaf.size() * sizeof(wchar_t));
    name.Buffer = const_cast<wchar_t*>(leaf.data());
    OBJECT_ATTRIBUTES attributes{};
    attributes.Length = sizeof(attributes);
    attributes.RootDirectory = directory;
    attributes.ObjectName = &name;
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    attributes.SecurityDescriptor = acl;
    IO_STATUS_BLOCK io{};
    HANDLE opened = nullptr;
    const auto status = fn(&opened, GENERIC_WRITE | DELETE | SYNCHRONIZE | FILE_READ_ATTRIBUTES, &attributes, &io,
      nullptr, FILE_ATTRIBUTE_NORMAL, 0, FILE_CREATE,
      FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH, nullptr, 0);
    if (status < 0) return win_error(status);
    file = opened;
    return ERROR_SUCCESS;
  }

  inline DWORD replace(HANDLE file, HANDLE directory, const std::wstring& leaf)
  {
    using set_fn = NTSTATUS (NTAPI *)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);
    static const auto fn = native<set_fn>("NtSetInformationFile");
    if (!fn) return ERROR_PROC_NOT_FOUND;
    if (!valid_leaf(leaf)) return ERROR_INVALID_NAME;
    const DWORD bytes = static_cast<DWORD>(leaf.size() * sizeof(wchar_t));
    const size_t size = sizeof(FILE_RENAME_INFORMATION) + bytes;
    std::vector<std::max_align_t> buffer((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    auto* info = reinterpret_cast<FILE_RENAME_INFORMATION*>(buffer.data());
    info->ReplaceIfExists = TRUE;
    info->RootDirectory = directory;
    info->FileNameLength = bytes;
    std::memcpy(info->FileName, leaf.data(), bytes);
    IO_STATUS_BLOCK io{};
    const auto status = fn(file, &io, info, static_cast<ULONG>(size), FileRenameInformation);
    return status < 0 ? win_error(status) : ERROR_SUCCESS;
  }

  inline void discard(HANDLE file)
  {
    FILE_DISPOSITION_INFO disposition{};
    disposition.DeleteFile = TRUE;
    SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof(disposition));
    CloseHandle(file);
  }
}
