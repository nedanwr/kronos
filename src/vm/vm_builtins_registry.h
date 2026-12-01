#ifndef KRONOS_VM_BUILTINS_REGISTRY_H
#define KRONOS_VM_BUILTINS_REGISTRY_H

#include "vm_builtins.h"
#include <stddef.h>

BuiltinHandler vm_find_builtin(const char *name);

// Enumerate registered built-in names in sorted order (NULL when out of range).
size_t vm_builtin_count(void);
const char *vm_builtin_name_at(size_t index);

#endif
