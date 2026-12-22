// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>

// Caller restores the menu on failure. The game restores it on normal exit.
bool poom_cyberlab_start(void);
