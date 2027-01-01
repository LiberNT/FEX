// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdlib>

namespace FEXCore::Allocator {
inline void* aligned_alloc(size_t Align, size_t Size) {
  void* Ptr {};
  return ::posix_memalign(&Ptr, Align < sizeof(void*) ? sizeof(void*) : Align, Size) ? nullptr : Ptr;
}
inline void aligned_free(void* Ptr) {
  ::free(Ptr);
}

enum class ProtectOptions { None };
enum class THPControl { Disable, Enable };

void* VirtualReserve(size_t Size, bool Execute = false);
bool VirtualCommit(void* Ptr, size_t Size, bool Execute = false);
void VirtualFree(void* Ptr, size_t Size);
inline bool VirtualProtect(void*, size_t, ProtectOptions) {
  return true;
}
inline void VirtualName(const char*, const void*, size_t) { }
inline void VirtualTHPControl(const void*, size_t, THPControl) { }
} // namespace FEXCore::Allocator
