/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Dyne.org foundation
 * Designed, written and maintained by Denis Roio <jaromil@dyne.org>
 */
#include "sixel-screen.h"
#include <stdio.h>
#include <string.h>

int main(void)
{
    const char *version = sixel_screen_version();
    if (version == NULL || strcmp(version, EXPECTED_VERSION) != 0 ||
        strcmp(version, SIXEL_SCREEN_VERSION) != 0) {
        fprintf(stderr, "version mismatch: library=%s, header=%s, project=%s\n",
                version ? version : "(null)", SIXEL_SCREEN_VERSION,
                EXPECTED_VERSION);
        return 1;
    }
    return 0;
}
