// SPDX-License-Identifier: GPL-3.0-or-later
// Files are opened in binary mode, as on Linux, by the C++ models of the test collections
#pragma once
#include <fstream>
#include <string>

namespace std {
class lvd_ifstream : public ifstream {
public:
   lvd_ifstream() = default;
   explicit lvd_ifstream(const char *name, ios_base::openmode mode = ios_base::in)
      : ifstream(name, mode | ios_base::binary) {}
   explicit lvd_ifstream(const string &name, ios_base::openmode mode = ios_base::in)
      : ifstream(name, mode | ios_base::binary) {}

   // The system does not write into pages which are only reserved, see sys/mman.h
   lvd_ifstream &read(char *data, streamsize size)
   {
      for (streamsize i = 0; i < size; i += 4096)
         *static_cast<volatile char *>(data + i) = 0;
      ifstream::read(data, size);
      return *this;
   }
};
}

#define ifstream lvd_ifstream
