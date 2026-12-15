#pragma once
#include <stddef.h>
/* base must be the app's existing private files directory. 0 on success.
   The returned absolute path is read-only game data. Save to a sibling. */
int nb_extract(const char *base, char *root, size_t length);
