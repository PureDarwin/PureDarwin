// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The smallest libSystem program, for bringing up a PDPolyglot direction
#include <stdio.h>

int main(int argc, char** argv) {
  printf("hello from %s, %d argument%s\n", argv[0], argc - 1, argc == 2 ? "" : "s");
  return 0;
}
