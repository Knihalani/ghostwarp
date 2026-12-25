// gw_test.h - shared test helpers. FROZEN CONTRACT.
#pragma once
#include <gtest/gtest.h>

#include "ghostwarp/ghostwarp.h"

// Contract tests run against stubs too: they are skipped until the module under test (or one it needs) exists. A skipped test in a finished module is a bug.
#define GW_SKIP_IF_STUB(code) \
  if ((code) == GW_ERROR_NOT_IMPLEMENTED) GTEST_SKIP() << "not implemented yet: " #code
