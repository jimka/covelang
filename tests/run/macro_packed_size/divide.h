#pragma once

#define DIVIDED(size) ((int)(90 / ((int)(size) - 16)) + 20)
#define DIVIDED_BESIDE(size, n) (DIVIDED(size) + (int)sizeof(n))
