// SPDX-License-Identifier: MIT
#pragma once
#define PR_GET_MDWE 66
inline int prctl(int, unsigned long, unsigned long, unsigned long, unsigned long) {
  return -1;
}
