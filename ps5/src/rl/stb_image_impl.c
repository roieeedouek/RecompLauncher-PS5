/* RecompLauncher for PS5 - The one place stb_image and stb_image_write are compiled.
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * In C, with warnings off, like the kit's other vendored C. No stdio: the
 * console's file calls go through rl::files, and pictures arrive in memory. */

#define STBI_NO_STDIO
#define STBI_FAILURE_USERMSG
#define STB_IMAGE_IMPLEMENTATION
#include "third_party/stb/stb_image.h"

#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/stb/stb_image_write.h"
