// SPDX-License-Identifier: MIT
#include "Interface/Core/LookupCache.h"
#include "Interface/Core/SharedCodeBufferManager.h"

#include <FEXCore/fextl/memory.h>
#include <FEXCore/Utils/AllocatorHooks.h>
#include <FEXCore/Utils/LogManager.h>
#include <FEXCore/Utils/MathUtils.h>

#include <algorithm>

#ifndef _WIN32
#include <FEXCore/Utils/PrctlUtils.h>
#endif

namespace FEXCore::CPU {
static constexpr size_t INITIAL_CODE_SIZE = 1024 * 1024 * 16;
// We don't want to move above 128MB atm because that means we will have to encode longer jumps
static constexpr size_t MAX_CODE_SIZE = 1024 * 1024 * 128;

CodeBuffer::CodeBuffer(size_t Size)
  : AllocatedSize(Size) {
  Ptr = static_cast<uint8_t*>(FEXCore::Allocator::VirtualReserve(Size, true));
  LOGMAN_THROW_A_FMT(!!Ptr, "Couldn't allocate code buffer");

  // Protect the last page of the allocated buffer to trigger SIGSEGV on write access
  uintptr_t LastPageAddr = AlignDown(reinterpret_cast<uintptr_t>(Ptr) + Size - 1, FEXCore::Utils::FEX_PAGE_SIZE);
#ifdef _WIN32
  ::VirtualAlloc(reinterpret_cast<void*>(LastPageAddr), FEXCore::Utils::FEX_PAGE_SIZE, MEM_COMMIT, PAGE_NOACCESS);
#endif
  if (!FEXCore::Allocator::VirtualProtect(reinterpret_cast<void*>(LastPageAddr), FEXCore::Utils::FEX_PAGE_SIZE,
                                          FEXCore::Allocator::ProtectOptions::None)) {
    LogMan::Msg::EFmt("Failed to mprotect last page of code buffer.");
  }

  FEXCore::Allocator::VirtualName("FEXMemJIT", Ptr, Size);

  // Huge-pages reduce the amount of iTLB misses dramatically when it works.
  FEXCore::Allocator::VirtualTHPControl(Ptr, Size, FEXCore::Allocator::THPControl::Enable);

  LookupCache = fextl::make_unique<GuestToHostMap>();
}

CodeBuffer::~CodeBuffer() {
  FEXCore::Allocator::VirtualFree(Ptr, AllocatedSize);
}

CodeBuffer::Allocation CodeBuffer::Allocate(size_t Size) {
  Size = FEXCore::AlignUp(Size, 16);

  auto Offset = Used.load(std::memory_order_relaxed);
  do {
    LOGMAN_THROW_A_FMT(Offset % 16 == 0, "Buffer needs to always be 16B aligned!");
    LOGMAN_THROW_A_FMT(Offset <= UsableSize(), "Code buffer allocated past its end");
    if (Size > UsableSize() - Offset) {
      // Couldn't fit.
      return {};
    }
  } while (!Used.compare_exchange_weak(Offset, Offset + Size, std::memory_order_relaxed));

  Commit(Offset + Size);

  // Managed to fit.
  return {
    .BufferBase = Ptr,
    .BufferAllocationOffset = Ptr + Offset,
  };
}

void CodeBuffer::Commit(size_t End) {
  static constexpr size_t CommitGranule = 1024 * 1024;
  auto Current = Committed.load(std::memory_order_acquire);
  if (End <= Current) {
    return;
  }

  const auto NewCommitted = std::min<size_t>(AlignUp(End, CommitGranule), UsableSize());
  const bool Result = FEXCore::Allocator::VirtualCommit(Ptr + Current, NewCommitted - Current, true);
  LOGMAN_THROW_A_FMT(Result, "Failed to commit the code buffer");

  while (Current < NewCommitted && !Committed.compare_exchange_weak(Current, NewCommitted, std::memory_order_release, std::memory_order_acquire)) {
  }
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::AllocateNew(size_t Size) {
#ifndef _WIN32
  // MDWE (Memory-Deny-Write-Execute) is a new Linux 6.3 feature.
  // It's equivalent to systemd's `MemoryDenyWriteExecute` but implemented entirely in the kernel.
  //
  // MDWE prevents applications from creating RWX memory mappings.
  // This prevents FEX from doing anything JIT related, as FEX uses RWX for JIT memory mappings.
  //
  // A potential workaround to make FEX work with MDWE is to call mprotect every time we need to write or modify code.
  // Alternatively, FEX could use a memory mirror where one half is mapped as RW and the other is RX.
  //
  // Once MDWE is enabled with the prctl, the feature is sealed and it can /NOT/ be turned off.
  //
  // Status of MDWE is queried through prctl using `PR_GET_MDWE`:
  // -1: The kernel doesn't support MDWE
  // 0: MDWE is supported but disabled
  // >0: MDWE is enabled, hence prohibiting RWX mappings
  int MDWE = ::prctl(PR_GET_MDWE, 0, 0, 0, 0);
  if (MDWE != -1 && MDWE != 0) {
    LogMan::Msg::EFmt("MDWE was set to 0x{:x} which means FEX can't allocate executable memory", MDWE);
  }
#endif

  auto Buffer = fextl::make_shared<CodeBuffer>(Size);

  OnCodeBufferAllocated(Buffer);

  return Buffer;
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::GetLatest() {
  std::scoped_lock lk {LatestLock};
  if (!Latest) {
    Latest = AllocateNew(INITIAL_CODE_SIZE);
  }
  return Latest;
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::StartLargerCodeBuffer() {
  std::scoped_lock lk {LatestLock};
  Latest = AllocateNew(Latest ? std::min<size_t>(Latest->AllocatedSize * 2, MAX_CODE_SIZE) : INITIAL_CODE_SIZE);
  return Latest;
}

fextl::shared_ptr<CodeBuffer> SharedCodeBufferManager::StartMaximalCodeBuffer() {
  std::scoped_lock lk {LatestLock};
  Latest = AllocateNew(MAX_CODE_SIZE);
  return Latest;
}
} // namespace FEXCore::CPU
