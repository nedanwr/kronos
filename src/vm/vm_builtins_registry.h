#ifndef KRONOS_VM_BUILTINS_REGISTRY_H
#define KRONOS_VM_BUILTINS_REGISTRY_H

#include "vm_builtins.h"
#include <stddef.h>

BuiltinHandler vm_find_builtin(const char *name);
// Look up a function exported by a built-in module such as "math".
BuiltinHandler vm_find_module_builtin(const char *module, const char *name);

// Enumerate registered built-in names in sorted order (NULL when out of range).
size_t vm_builtin_count(void);
const char *vm_builtin_name_at(size_t index);
// Module of the built-in at index, or NULL if it is global only.
const char *vm_builtin_module_at(size_t index);

#endif
