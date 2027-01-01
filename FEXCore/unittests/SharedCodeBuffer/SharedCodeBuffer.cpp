// SPDX-License-Identifier: MIT
#include "Interface/Core/SharedCodeBufferManager.cpp"

#include <cstdio>
#include <functional>
#include <map>
#include <thread>

namespace {
constexpr size_t PageSize = FEXCore::Utils::FEX_PAGE_SIZE;
constexpr size_t MiB = 1024 * 1024;

// Buffers are only addresses here, handed out top-down like MEM_TOP_DOWN reservations.
uintptr_t NextTop = 0x7000'0000'0000ULL;
std::map<uintptr_t, uintptr_t> Committed;
std::function<void()> DuringCommit;
unsigned Checks, Failures;

void Check(bool Condition, const char* What) {
  ++Checks;
  if (!Condition) {
    ++Failures;
    printf("FAILED: %s\n", What);
  }
}

bool IsCommitted(const uint8_t* Ptr, size_t Size) {
  auto Address = reinterpret_cast<uintptr_t>(Ptr);
  const auto End = Address + Size;
  for (const auto& [RangeStart, RangeEnd] : Committed) {
    if (RangeStart <= Address && Address < RangeEnd) {
      Address = RangeEnd;
    }
  }
  return Address >= End;
}

// The allocation as one compiling thread makes it, from the buffer that thread holds.
template<typename Manager, typename Buffer>
uint8_t* Allocate(Manager& Buffers, const fextl::shared_ptr<Buffer>& Held, size_t Size) {
  if constexpr (requires { Buffers.AtomicAllocateBuffer(Size); }) {
    return Buffers.AtomicAllocateBuffer(Size).BufferAllocationOffset;
  } else {
    return Held->Allocate(Size).BufferAllocationOffset;
  }
}

bool Inside(const fextl::shared_ptr<FEXCore::CPU::CodeBuffer>& Buffer, const uint8_t* Ptr, size_t Size) {
  return Ptr >= Buffer->Ptr && Ptr + Size <= Buffer->Ptr + Buffer->UsableSize();
}

void TestPlainAllocation() {
  FEXCore::CPU::SharedCodeBufferManager Buffers;
  auto Buffer = Buffers.GetLatest();
  auto First = Allocate(Buffers, Buffer, 256);
  auto Second = Allocate(Buffers, Buffer, 3 * MiB);

  Check(First == Buffer->Ptr, "the first allocation starts the buffer");
  Check(IsCommitted(First, 256), "the first allocation is committed");
  Check(Second == First + 256, "allocations follow each other");
  Check(IsCommitted(Second, 3 * MiB), "an allocation over several granules is committed");
  Check(Allocate(Buffers, Buffer, Buffer->UsableSize()) == nullptr, "an allocation that does not fit is refused");
  Check(Allocate(Buffers, Buffer, Buffer->UsableSize() - 3 * MiB - 256) != nullptr, "the rest of the buffer can be used");
  Check(Allocate(Buffers, Buffer, 16) == nullptr, "a full buffer refuses everything");
  Check(!IsCommitted(Buffer->Ptr + Buffer->UsableSize(), PageSize), "the guard page is never committed");
}

// Another thread finds the buffer full and replaces it while this one is inside the commit call.
void TestReplacedDuringCommit() {
  FEXCore::CPU::SharedCodeBufferManager Buffers;
  auto Old = Buffers.GetLatest();
  const size_t Size = Old->UsableSize() - 4096;
  fextl::shared_ptr<FEXCore::CPU::CodeBuffer> New;

  DuringCommit = [&] {
    std::thread([&] { New = Buffers.StartLargerCodeBuffer(); }).join();
  };
  auto InOld = Allocate(Buffers, Old, Size);

  Check(New != nullptr && New != Old && Buffers.GetLatest() == New, "the buffer was replaced during the commit");
  Check(New->Ptr < Old->Ptr, "the new buffer is below the old one");
  Check(Inside(Old, InOld, Size) && IsCommitted(InOld, Size), "the allocation in progress is committed in its own buffer");

  auto A = Allocate(Buffers, New, 4096);
  auto B = Allocate(Buffers, New, 4096);
  Check(Inside(New, A, 4096) && Inside(New, B, 4096) && A != B, "two threads get their own part of the new buffer");
  Check(IsCommitted(A, 4096), "the first allocation in the new buffer is committed");
  Check(IsCommitted(B, 4096), "the second allocation in the new buffer is committed");
}

// A thread that still holds the replaced buffer must not be given memory of the new one: only the old one is kept alive by it.
void TestHolderOfReplacedBuffer() {
  FEXCore::CPU::SharedCodeBufferManager Buffers;
  auto Old = Buffers.GetLatest();
  auto New = Buffers.StartLargerCodeBuffer();
  auto Ptr = Allocate(Buffers, Old, 4096);

  Check(Inside(Old, Ptr, 4096), "the allocation comes from the buffer the thread holds");
  Check(IsCommitted(Ptr, 4096), "the allocation in the replaced buffer is committed");
  Ptr = Allocate(Buffers, New, 4096);
  Check(Inside(New, Ptr, 4096) && IsCommitted(Ptr, 4096), "the new buffer is not affected");
}
} // namespace

namespace FEXCore::Allocator {
void* VirtualReserve(size_t Size, bool) {
  NextTop -= Size + 0x10000;
  return reinterpret_cast<void*>(NextTop);
}
bool VirtualCommit(void* Ptr, size_t Size, bool) {
  if (auto Hook = std::exchange(DuringCommit, {})) {
    Hook();
  }
  auto& End = Committed[reinterpret_cast<uintptr_t>(Ptr)];
  End = std::max(End, reinterpret_cast<uintptr_t>(Ptr) + Size);
  return true;
}
void VirtualFree(void*, size_t) { }
} // namespace FEXCore::Allocator

namespace LogMan {
namespace Throw {
  void MFmt(const char* fmt, const fmt::format_args&) {
    printf("FAILED assertion: %s\n", fmt);
    abort();
  }
} // namespace Throw
namespace Msg {
  void MFmtImpl(DebugLevels, const char* fmt, const fmt::format_args&) {
    printf("%s\n", fmt);
  }
} // namespace Msg
} // namespace LogMan

int main() {
  TestPlainAllocation();
  TestReplacedDuringCommit();
  TestHolderOfReplacedBuffer();
  printf("SharedCodeBuffer: %u checks, %u failures\n", Checks, Failures);
  return Failures != 0;
}
