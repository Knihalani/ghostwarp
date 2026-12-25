// parameters.h - takes a packed parameter block apart again, as PTX lays it out: every parameter at its natural alignment.
#pragma once
#include <cstdint>
#include <cstring>

template <class T>
T next_parameter(const unsigned char*& at) {
  at = (const unsigned char*)(((uintptr_t)at + alignof(T) - 1) / alignof(T) * alignof(T));
  T v;
  memcpy(&v, at, sizeof v);
  at += sizeof v;
  return v;
}
