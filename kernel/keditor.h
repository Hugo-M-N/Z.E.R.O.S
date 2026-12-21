#pragma once
#include "kzeros.h"

/* Editor de texto nano-like para el kernel Z.E.R.O.S.
 * Abre path para edición; devuelve 0 al salir, -1 si error. */
int keditor_open(kzeros_mount_t *fs, const char *path);
