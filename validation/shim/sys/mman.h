// SPDX-License-Identifier: GPL-3.0-or-later
// The part of mmap() used by the C++ models of the test collections, for Windows
#pragma once
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef ERROR
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_PRIVATE 2
#define MAP_NORESERVE 4
#define MAP_ANONYMOUS 32
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED (reinterpret_cast<void *>(-1))

// As on Linux a page takes memory only once it is used
static inline char *&lvd_mmap_base() { static char *p = nullptr; return p; }
static inline char *&lvd_mmap_limit() { static char *p = nullptr; return p; }

static LONG CALLBACK lvd_mmap_fault(EXCEPTION_POINTERS *e)
{
   if (e->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION)
      return EXCEPTION_CONTINUE_SEARCH;

   char *addr = reinterpret_cast<char *>(e->ExceptionRecord->ExceptionInformation[1]);
   if (addr < lvd_mmap_base() || addr >= lvd_mmap_limit())
      return EXCEPTION_CONTINUE_SEARCH;

   const size_t kBlock = 1 << 20;
   char *block = lvd_mmap_base() + (addr - lvd_mmap_base()) / kBlock * kBlock;
   const size_t left = lvd_mmap_limit() - block;
   if (VirtualAlloc(block, left < kBlock ? left : kBlock, MEM_COMMIT, PAGE_READWRITE) == nullptr)
      return EXCEPTION_CONTINUE_SEARCH;

   return EXCEPTION_CONTINUE_EXECUTION;
}

static inline void *mmap(void *, size_t size, int, int, int, long)
{
   // Only one block for each file is needed
   if (lvd_mmap_base() != nullptr)
      return MAP_FAILED;

   void *p = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_READWRITE);
   if (p == nullptr)
      return MAP_FAILED;

   lvd_mmap_base() = static_cast<char *>(p);
   lvd_mmap_limit() = lvd_mmap_base() + size;
   AddVectoredExceptionHandler(1, lvd_mmap_fault);
   return p;
}

static inline int munmap(void *p, size_t)
{
   if (p == lvd_mmap_base())
      lvd_mmap_base() = lvd_mmap_limit() = nullptr;

   return VirtualFree(p, 0, MEM_RELEASE) ? 0 : -1;
}
